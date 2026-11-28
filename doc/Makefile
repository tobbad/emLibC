# Minimal Makefile for LaTeX project

LATEXMK=latexmk -pdf -shell-escape -interaction=nonstopmode -halt-on-error
MAIN=main
OUT=emLibC

all: pdf pdf_en

.PHONY: all pdf pdf_en clean distclean tar

pdf:
	$(LATEXMK) -jobname=$(OUT) $(MAIN).tex

pdf_en:
	$(LATEXMK) -jobname=$(OUT)_en $(MAIN)_en.tex

clean:
	rm -f *.aux *.log *.toc *.out *.lof *.lot *.lol *.idx *.ilg *.ind *.fls *.fdb_latexmk

distclean: clean
	rm -f $(OUT).pdf $(OUT)_en.pdf $(MAIN).pdf $(MAIN)_en.pdf

tar:
	tar  -cvf $(MAIN).tar *.tex
	tar  -rf  $(MAIN).tar  Makefile
	tar  -rf  $(MAIN).tar  pic/*
	gzip -f $(MAIN).tar

#dot: 	statemachine.png
#	cat dot/radio_statemachine.dot | dot -Tpng > statemachine.png
