#!/bin/bash
#SBATCH --job-name=piloto
#SBATCH --partition=hype
#SBATCH --nodes=1
#SBATCH --ntasks-per-node=20
#SBATCH --exclusive
#SBATCH --time=00:30:00
#SBATCH --output=logs/%x_%j.out
#SBATCH --error=logs/%x_%j.err

# Piloto, em 1 nó (cerca de 10 min). Responde, antes dos experimentos:
#   1. o processo todo (compilar, rodar, gravar o CSV) funciona na hype?
#   2. quanto o sequencial leva com PASSOS = 1000 em cada N (calibração)?
#   3. fixar os processos nos núcleos (bind) muda o tempo ou a variação?
# Submeta da raiz do projeto: sbatch slurm/piloto.slurm

cd "$SLURM_SUBMIT_DIR" || exit 1

VERSOES=seq TAMANHOS="1024 4096 8192" REPS=1 \
  SAIDA="dados/piloto_${SLURM_JOB_ID}_seq.csv" scripts/experimentos.sh

VERSOES=mpi_ia TAMANHOS=4096 PROCS="4 20" BINDS="none core socket" REPS=3 \
  SAIDA="dados/piloto_${SLURM_JOB_ID}_bind.csv" scripts/experimentos.sh
