#!/bin/bash
#SBATCH --job-name=ondas
#SBATCH --partition=hype
#SBATCH --nodes=1
#SBATCH --ntasks-per-node=20
#SBATCH --exclusive
#SBATCH --time=04:00:00
#SBATCH --output=logs/%x_%j.out
#SBATCH --error=logs/%x_%j.err

# Experimentos completos. Submeta da raiz do projeto, escolhendo os nós:
#   sbatch -N 1 slurm/experimentos.slurm    seq e P = 1, 2, 4, 8, 16, 20
#   sbatch -N 2 slurm/experimentos.slurm    P = 20 (10 por nó) e 40 (20 por nó)
#   sbatch -N 4 slurm/experimentos.slurm    P = 40 (10 por nó) e 80 (20 por nó)
#
# A configuração vem de variáveis de ambiente (ver scripts/experimentos.sh),
# que o sbatch repassa ao job. Exemplo de teste curto em 2 nós:
#   VERSOES=mpi_ia TAMANHOS="1024 4096" REPS=2 sbatch -N 2 -t 00:20:00 slurm/experimentos.slurm
#
# Os resultados vão para dados/ e a saída do job para logs/.
# --exclusive: nenhum outro job divide o nó durante as medições.

cd "$SLURM_SUBMIT_DIR" || exit 1
scripts/experimentos.sh
