# serial — Konsolen-Eingabe über UART

Dieses Dokument beschreibt den Empfangsweg von `wire/src/serial.c` und
`wire/inc/serial.h` in der Fassung vom November 2026. Sie ersetzt die
Lösung vom Oktober 2026, bei der die DMA in ein eigenes Feld `rx_buf`
schrieb und `serial_rx_collect_line()` die Zeilen im Interrupt
zusammensetzte.

Kurz gesagt:

* Die UART-DMA schreibt **direkt in `isio.buffer[SIO_RX]->mem`**, auch die
  Zeilenenden. `rx_buf`, `rx_line` und `serial_rx_collect_line()` gibt es
  nicht mehr.
* Mit **CR oder LF** (ENTER) wird der Puffer `BUFFER_READY`, die Eingabe ist
  vollständig.
* Ohne Zeilenende gilt die Eingabe als vollständig, wenn sich der Puffer
  **`SERIAL_RX_TIMEOUT_MS`** lang nicht geändert hat (nicht im Zeilenmodus).
* Erst dann wird sie **im Hauptprogramm** (`serial_scan()`) auf `isio.state`
  angewendet, nicht mehr im Interrupt.

Geprüft am Board: Konsole über UART im Betrieb und an den Boot-Abfragen
(SLOT, CHANNEL, FREQBAND, FREQUENCY OFFSET) in `Core/Src/main.c`.

Der USB-Empfang (`urx_buffer`, `HAL_PCD_MODULE_ENABLED`) ist davon **nicht**
betroffen und läuft wie bisher, siehe Abschnitt 8.

---

## 1. Datenfluss

```
 UART RX ──DMA──▶ isio.buffer[SIO_RX]->mem[used ...]       hängt an, inkl. \r \n
                     │  Leitung eine Zeichenzeit still (IDLE) oder DMA voll
                     ▼
        HAL_UARTEx_RxEventCallback(huart, size)            ← Interrupt
            used += size, rx_tick = jetzt
            CR/LF dabei?  ja → BUFFER_READY, Empfang bleibt aus
                          nein → BUFFER_USED, Empfang hinter mem[used] neu starten
                     │
                     ▼  Hauptprogramm, gepollt
        serial_rx_line()                                    ← serial_scan()
            vollständig?  (BUFFER_READY  oder  Timeout)       serial_waitForNumber()
            CR entfernen, bei LF abschneiden, klein schreiben
                     │
                     ▼
        serial_scan():   serial_apply_change(mem) → isio.state
        serial_waitForNumber():   strtol(mem), *key = mem
```

Eine Zeichenzeit dauert bei 115 200 Baud etwa 87 µs. Tippt ein Mensch, wird
jedes Zeichen zu einem eigenen Empfangs-Ereignis. Weil jedes Ereignis an
`mem[used]` **anhängt** statt zu überschreiben, ergibt `1`, `3`, ENTER die
eine Eingabe `"13"`.

---

## 2. Zustand

| Feld | Bedeutung |
|---|---|
| `isio.buffer[SIO_RX]->used` | Anzahl empfangener Bytes; die DMA schreibt ab `mem[used]` |
| `isio.buffer[SIO_RX]->state` | `BUFFER_USED`: Eingabe wird noch gesammelt. `BUFFER_READY` **und** `used > 0`: Eingabe vollständig. `BUFFER_READY` mit `used == 0`: leer |
| `isio.rx_tick` | `HAL_GetTick()` der letzten Änderung des Puffers (im Callback gesetzt) |
| `isio.ready[SIO_RX]` | Die Eingabe wurde ausgeliefert. Der Aufrufer gibt sie frei (`keyboard_reset()` bzw. `buffer_reset(&rxb)`); hat er das nicht getan, verwirft sie der nächste Aufruf von `serial_rx_line()` |
| `line_mode` (modul-lokal) | Zeilenmodus an: Timeout aus, nur ENTER schliesst ab |

`BUFFER_READY` hat in `buffer.h` auch die Bedeutung „leer“ (`buffer_reset()`
setzt es). „Vollständige Eingabe“ ist darum immer `BUFFER_READY && used > 0`.

Der Puffer kommt aus `sio_t.buffer[SIO_RX]` (in der Firmware `rxb`,
`RX_BUFFER_SIZE` = `sizeof(AppliFrame_t)` = 48 Byte). Ein Byte bleibt immer
frei, damit `mem` mit `'\0'` endet; eine Eingabe hat also höchstens
`size - 1` Zeichen.

---

## 3. Wann ist eine Eingabe vollständig?

1. **ENTER**: Unter den neuen Bytes ist ein `'\r'` oder `'\n'`
   (`HAL_UARTEx_RxEventCallback()`). GTKTerm sendet bei ENTER nur `'\r'`,
   Docklight je nach Einstellung `'\r'`, `'\n'` oder `"\r\n"`. Alle
   Varianten funktionieren.
2. **Timeout** (nur ausserhalb des Zeilenmodus): `used > 0` und seit
   `isio.rx_tick` sind `SERIAL_RX_TIMEOUT_MS` vergangen
   (`serial_rx_line()`). Vorher wird geprüft, dass gerade kein Byte unterwegs
   ist (DMA-Zähler unverändert); dann wird der laufende Empfang mit
   `HAL_UART_AbortReceive()` angehalten, damit die DMA nicht in die
   ausgelieferte Eingabe schreibt.
3. **Puffer voll**: `used == size - 1` (`serial_rx_restart()`).

Sobald die Eingabe vollständig ist, wird der Empfang **nicht** neu
gestartet. Er läuft erst wieder, wenn die Eingabe abgeholt und verworfen
wurde (Abschnitt 4).

```c
// serial.h, mit #ifndef überschreibbar
#define SERIAL_RX_TIMEOUT_MS 500
```

---

## 4. Abholen: `serial_rx_line()`

Wird aus dem Hauptprogramm von `serial_scan()` und
`serial_waitForNumber()` aufgerufen, nie aus einem Interrupt.

1. **Vorherige Eingabe freigeben**: Normalerweise gibt der Aufrufer sie
   selbst frei, an den Boot-Abfragen mit `keyboard_reset(rb_system.sDev)`
   (→ `serial_reset()`), in der Hauptschleife mit `buffer_reset(&rxb)`. Der
   Empfang kann dann schon wieder laufen und wird hier **nicht** angehalten,
   sonst gingen gerade getippte Zeichen verloren. Liegt die ausgelieferte
   Eingabe noch im Puffer (`BUFFER_READY`, `used > 0`, Empfang ruht), wird
   sie hier mit `buffer_reset()` verworfen, z. B. eine ungültige Eingabe an
   einer Boot-Abfrage, die sonst jede neue Eingabe blockieren würde. In
   beiden Fällen wird `isio.ready[SIO_RX]` gelöscht.
2. **`serial_rx_watchdog()`**: startet den Empfang, falls er nicht läuft.
3. **Vollständig?** Siehe Abschnitt 3. Nein → Rückgabe 0.
4. **Aufbereiten**, im Puffer selbst:
   * jedes `'\r'` wird entfernt, auch mitten im Text,
   * ein `'\n'` am Anfang wird übersprungen (z. B. das LF eines vorherigen
     CR LF),
   * beim ersten `'\n'` nach Text wird abgeschnitten,
   * der Rest wird mit 0 gefüllt, `used` = Länge,
   * `buffer_tolower()`.
5. `isio.ready[SIO_RX] = true`, Rückgabe = Länge (0 bei leerer Eingabe).

Die ausgelieferte Eingabe **bleibt bis zum nächsten Aufruf** in `mem`
stehen. Darum darf `serial_waitForNumber()` `*key` auf `mem` zeigen lassen,
und eine ungültige Eingabe (z. B. Slot `4`) wird nicht bei jedem Poll erneut
gelesen.

| empfangen | ausgeliefert |
|---|---|
| `"15\r"` (GTKTerm) | `"15"` |
| `"15\r\n"`, `"15\n"` | `"15"` |
| `"\rsddd\r\n"` in einem Stück | `"sddd"` |
| `"sd\rdd\r\n"` in einem Stück | `"sddd"` |
| `"Del\r"` | `"del"` |
| `"\r"` allein | leere Eingabe, Rückgabe 0, beim nächsten Aufruf verworfen |
| `"ab\r\ncd\r\n"` in einem Stück | `"ab"`, `"cd"` geht verloren |

---

## 5. Empfang starten: `serial_rx_restart()`

```c
free = size - 1 - used;                       // ein Byte für '\0'
HAL_UARTEx_ReceiveToIdle_DMA(uart, &mem[used], free);
```

* Startet nicht, solange eine vollständige Eingabe wartet oder der Empfang
  schon läuft (`RxState != HAL_UART_STATE_READY`).
* Ist kein Platz mehr frei, wird der Puffer `BUFFER_READY` (Fall 3 oben).
* Löscht vorher die Fehler-Flags (ORE, FE, NE, PE). Bei leerem Puffer wird
  ausserdem ein noch im Empfangsregister liegendes Byte verworfen
  (`UART_RXDATA_FLUSH_REQUEST`), typischerweise das LF eines CR LF, das
  ankam, während der Empfang aus war.

Aufgerufen wird sie vom Rx-Callback, vom Fehler-Callback
(`HAL_UART_ErrorCallback()`, nach ORE/FE/NE), von `serial_reset()` und von
`serial_rx_watchdog()`.

**Half-Transfer:** Im Normal-Modus ruft die HAL den Rx-Callback auch bei
halb gefüllter DMA auf (`HAL_UART_RXEVENT_HT`), die Übertragung läuft dabei
weiter. Diese Ereignisse werden ignoriert; die Bytes zählt erst das folgende
IDLE- oder TC-Ereignis.

---

## 6. Zeilenmodus

```c
void serial_set_line_mode(bool on);   // serial.h
```

* `on = true`: Nur ENTER schliesst eine Eingabe ab, **das Timeout ist aus**.
  Für die Boot-Abfragen, an denen Zahlen von Hand getippt werden; eine Pause
  beim Tippen von `-21978` darf die Eingabe nicht vorzeitig beenden.
* `on = false` (nach dem Start): ENTER oder Timeout.

Das Sammeln mehrerer Zeichen braucht keinen eigenen Modus mehr, das macht
der Empfang jetzt immer (Abschnitt 1).

**Entfallen:** Rücktaste/DEL. Die alte `serial_rx_collect_line()` löschte
damit das letzte Zeichen; jetzt landen `0x08`/`0x7f` als normale Zeichen in
der Eingabe.

### Verwendung in der Firmware (`Core/Src/main.c`)

```c
serial_set_line_mode(true);          // vor der SLOT-Abfrage
keyboard_reset(rb_system.sDev);      // -> serial_reset()
printf("SLOT (1, 3, 5, 7, 9, 11, 13, 15)? " NL);
while (pers->my_slot == -1) {
    pers->my_slot = serial_waitForNumber(&key);
    ...
    if (*key == 'r') rb_system_reset();
    if (*key == 'd') persistent_delete_reboot();
}
... CHANNEL?, FREQBAND?, FREQUENCY OFFSET [Hz]? ...
serial_set_line_mode(false);         // nach der Offset-Abfrage
```

Bedienung von Hand: Wert tippen, **ENTER**. Auch `r` und `d` brauchen an den
Abfragen ein ENTER. Die Firmware gibt kein Echo zurück; im Terminal das
lokale Echo einschalten (GTKTerm: *Configuration → Local echo*).

---

## 7. Die Funktionen im Einzelnen

### `serial_scan()` (über `keyboard_scan(rb_system.sDev)`)

* USB zuerst (`HAL_PCD_MODULE_ENABLED`): Liegt in `urx_buffer` eine
  Eingabe, wird sie angewendet und mit `buffer_transfer()` nach
  `isio.buffer[SIO_RX]` übernommen. Dieser Teil stand früher in `_read()`.

* Ruft `serial_rx_line()` auf. Keine vollständige Eingabe → 0.
* Sonst `serial_apply_change(mem)`: eine Zahl schaltet die entsprechende
  Taste in `isio.state`. Danach ggf. `Apply Key = …`.
* Rückgabe: Länge der Eingabe. Das Hauptprogramm wertet `rxb.mem` danach
  noch selbst aus (`d`, `r`, `rb_action()`).

`serial_apply_change()` läuft damit im Hauptprogramm. Vorher lief es im
UART-Interrupt; dort ist `printf` (blockierendes `HAL_UART_Transmit`/USB)
nicht sicher, und `in_interrupt()` ist ein Stub, der immer `false` liefert.

### `serial_waitForNumber(char **key)`

Wird in einer Schleife gepollt, wartet nicht selbst.

* `*key` zeigt **immer** auf gültigen Text: `""`, solange nichts vorliegt,
  sonst auf die Eingabe (`isio.buffer[SIO_RX]->mem`). `key == NULL` ist
  erlaubt.
* Rückgabe: die Zahl (`strtol`, dezimal), oder −1, wenn keine vollständige
  Eingabe vorliegt, die Eingabe keine Ziffern hat (`r`, `del`) oder
  ausserhalb von `long` liegt.

| Eingabe | Rückgabe | `*key` |
|---|---|---|
| noch keine | −1 | `""` |
| `13` ENTER | 13 | `"13"` |
| `-21978` ENTER | −21978 | `"-21978"` |
| `r` ENTER | −1 | `"r"` |
| `12abc` ENTER | 12 | `"12abc"` |

−1 ist zugleich „keine Zahl“; eine echte Eingabe `-1` wird wie keine
Eingabe behandelt.

### `serial_reset()` (über `keyboard_reset()`)

Hält den Empfang an, leert RX- und TX-Puffer, löscht `isio.ready[SIO_RX]`
und `isio.state`, startet den Empfang neu. Eine halb getippte Eingabe aus
der vorherigen Boot-Abfrage gelangt so nicht in die nächste.

### `serial_rx_watchdog()`

Aus dem Hauptprogramm (Hauptschleife und `serial_rx_line()`). Startet den
Empfang unter gesperrten Interrupts neu, wenn er nicht läuft, z. B. nach
einem fehlgeschlagenen Neustart im Interrupt. Ohne laufenden Empfang würde
die Konsole jede Eingabe ignorieren, auch das `r`, das sie heilen könnte.

---

## 8. Behobene Fehler

* **DMA über das Pufferende:** Der Neustart lief ab `&mem[used]` mit der
  vollen Länge `RX_BUFFER_SIZE` und konnte damit bis zu `used` Bytes hinter
  den Puffer schreiben. Jetzt `size - 1 - used`.
* **`serial_reset()` überschrieb die Puffer-Struktur:**
  `memset(isio.buffer[SIO_RX], 0, RX_BUFFER_SIZE)` löschte die `buffer_t`
  selbst (48 Byte statt `sizeof(buffer_t)`) und den Speicher dahinter, in der
  Firmware `txb`. Entfernt; `buffer_reset()` leert `mem`.
* **`serial_rx_watchdog()`** war auskommentiert und ist wieder aktiv.
* **Ungültige Eingabe an den Boot-Abfragen** wurde bei jedem Poll erneut
  gelesen. Jetzt verwirft der nächste Aufruf sie (Abschnitt 4).

---

## 9. Grenzen und Hinweise

* **USB:** Der USB-CDC-Empfang läuft unverändert über `urx_buffer`
  (`tud_cdc_rx_cb()` in `Core/Src/tinyUSB.c`) und folgt diesen Regeln
  **nicht**. Bekannte Fehler dort: einzeln getippte Zeichen überschreiben sich
  (`1`, `5` ergibt `"55"`), und `"15\r"` scheitert an `cuint82int()`. Die
  Umstellung auf `isio.buffer[SIO_RX]` ist der nächste Schritt. Am PC
  heissen ST-Link-VCP (UART) und USB-Port des STM32 beide `/dev/ttyACM*`;
  `ls -l /dev/serial/by-id/` zeigt, welcher welcher ist.
* **Mehrere Zeilen in einem Stück:** Nur die erste wird ausgeliefert.
* **Zeilenlänge:** höchstens `size - 1` Zeichen; längere Eingaben werden
  beim Erreichen des Endes ohne Meldung als vollständig ausgeliefert.
* **Kein Echo**, siehe Abschnitt 6.
* **`_read()` liefert immer 0:** Newlib braucht beim Linken ein `_read`
  (`printf` zieht die stdio-Streams herein: `__sread` → `_read_r` →
  `_read`). Das `_read()` in `serial.c` gibt immer 0 zurück, stdin meldet also
  „keine Daten“. Ohne es griffe die schwache Version aus
  `Core/Src/syscalls.c`, die das nicht definierte `__io_getchar()` aufruft und
  bei `getchar()`/`scanf()` abstürzen würde. Der Kommentar über `_read()` in
  `serial.c` beschreibt, wie UART- und USB-Eingaben stattdessen ankommen.
* **Leeres `"\r"` vorab:** Der Kalibrier-Tab des Viewers und
  `measure_offset.py` senden vor einer Eingabe ein einzelnes `'\r'`. Das
  ergibt eine leere Eingabe, die verworfen wird, und stört nicht.
