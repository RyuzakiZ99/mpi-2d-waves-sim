# Compila as versões da simulação de ondas 2D.
#
#   make          compila todas as versões cujo código já existe em src/
#   make visual   sequencial com a animação no terminal (-DVISUAL)
#   make valida   compila e confere as versões MPI contra o sequencial
#   make perfil   biblioteca de perfil de MPI (ver scripts/perfil_mpi.c)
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

SEQ     = src/seq_2d_waves_sim.c
MPI_IA  = src/mpi_ia_2d_waves_sim.c
MPI_OPT = src/mpi_opt_2d_waves_sim.c

# A versão da IA (Fase 2) e a otimizada (Fase 6) entram em 'all' quando o
# código delas existir.
ALVOS = $(EXE)/seq
ifneq ($(wildcard $(MPI_IA)),)
  ALVOS += $(EXE)/mpi_ia
endif
ifneq ($(wildcard $(MPI_OPT)),)
  ALVOS += $(EXE)/mpi_opt
endif

.PHONY: all visual valida perfil clean

all: $(ALVOS)

visual: $(EXE)/seq_visual

valida: all
	scripts/valida.sh $(filter-out $(EXE)/seq,$(ALVOS))

perfil: $(EXE)/libperfil_mpi.so

$(EXE)/seq: $(SEQ) | $(EXE)
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

$(EXE)/seq_visual: $(SEQ) | $(EXE)
	$(CC) $(CFLAGS) -DVISUAL -o $@ $< $(LDLIBS)

$(EXE)/mpi_ia: $(MPI_IA) | $(EXE)
	$(MPICC) $(CFLAGS) -o $@ $< $(LDLIBS)

$(EXE)/mpi_opt: $(MPI_OPT) | $(EXE)
	$(MPICC) $(CFLAGS) -o $@ $< $(LDLIBS)

# Sem -march=native: só mede o tempo das chamadas MPI, não faz contas.
$(EXE)/libperfil_mpi.so: scripts/perfil_mpi.c | $(EXE)
	$(MPICC) -shared -fPIC -O2 -Wall -Wextra -o $@ $<

$(EXE):
	mkdir -p $@

clean:
	rm -f $(EXE)/seq $(EXE)/seq_visual $(EXE)/mpi_ia $(EXE)/mpi_opt $(EXE)/libperfil_mpi.so
