# Compila as versões da simulação de ondas 2D.
#
#   make          compila todas as versões cujo código já existe em src/
#   make visual   sequencial com a animação no terminal (-DVISUAL)
#   make valida   compila e confere as versões MPI contra o sequencial
#   make perfil   biblioteca de perfil de MPI (ver scripts/perfil_mpi.c)
#   make analise  gera as tabelas e os gráficos do relatório a partir de dados/
#   make relatorio  compila o relatório (docs/relatorio/relatorio.pdf)
#   make entrega  arquivo compactado da entrega (ENTREGA=nome.zip para mudar)
#   make clean    apaga os binários de exe/
#
# Todas as versões usam as mesmas flags, para a comparação ser justa.
# No PCAD, compile dentro do job: -march=native gera código para a CPU da
# máquina que compila, e o frontend não é um nó da hype.

CC     = gcc
MPICC  = mpicc
CFLAGS = -O3 -march=native -std=gnu11 -Wall -Wextra
LDLIBS = -lm

EXE = exe

SEQ = src/seq_2d_waves_sim.c

# Cada src/mpi_<nome>_2d_waves_sim.c vira $(EXE)/mpi_<nome>: a versão da IA
# (mpi_ia) e as etapas da otimizada (mpi_opt_mk1, mpi_opt_mk2...). A linha
# CSV de cada uma deve começar com esse mesmo nome.
MPI_FONTES = $(wildcard src/mpi_*_2d_waves_sim.c)
ALVOS      = $(EXE)/seq $(patsubst src/%_2d_waves_sim.c,$(EXE)/%,$(MPI_FONTES))

.PHONY: all visual valida perfil analise relatorio entrega clean

all: $(ALVOS)

visual: $(EXE)/seq_visual

valida: all
	scripts/valida.sh $(filter-out $(EXE)/seq,$(ALVOS))

perfil: $(EXE)/libperfil_mpi.so

analise:
	python3 scripts/analise.py

relatorio: analise
	latexmk -pdf -cd -interaction=nonstopmode -halt-on-error docs/relatorio/relatorio.tex

# Arquivo da entrega: código, scripts, jobs, dados brutos, logs e relatório.
# O PDF vai também na raiz do zip, para ser achado sem abrir pastas.
ENTREGA ?= trabalho3-mpi.zip
ENTREGA_ITENS = README.md Makefile .gitignore send_pcad.sh fetch_pcad.sh \
                src scripts slurm dados logs docs/prompts.txt \
                docs/relatorio/relatorio.tex docs/relatorio/relatorio.pdf \
                docs/relatorio/tabelas docs/relatorio/figuras

entrega: relatorio
	rm -f $(ENTREGA)
	zip -r -q $(ENTREGA) $(ENTREGA_ITENS)
	zip -j -q $(ENTREGA) docs/relatorio/relatorio.pdf
	@unzip -l $(ENTREGA) | tail -n 1 | awk '{print "$(ENTREGA): " $$2 " arquivos, " $$1 " bytes"}'

$(EXE)/seq: $(SEQ) | $(EXE)
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

$(EXE)/seq_visual: $(SEQ) | $(EXE)
	$(CC) $(CFLAGS) -DVISUAL -o $@ $< $(LDLIBS)

$(EXE)/mpi_%: src/mpi_%_2d_waves_sim.c | $(EXE)
	$(MPICC) $(CFLAGS) -o $@ $< $(LDLIBS)

# Sem -march=native: só mede o tempo das chamadas MPI, não faz contas.
$(EXE)/libperfil_mpi.so: scripts/perfil_mpi.c | $(EXE)
	$(MPICC) -shared -fPIC -O2 -Wall -Wextra -o $@ $<

$(EXE):
	mkdir -p $@

clean:
	rm -f $(EXE)/seq $(EXE)/seq_visual $(EXE)/mpi_* $(EXE)/libperfil_mpi.so
