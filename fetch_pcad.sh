#!/bin/bash
# Traz do PCAD os resultados brutos e os logs dos jobs.
# Uso: ./fetch_pcad.sh [usuario]
#
# Sem --delete: o local só acumula. Nada que já veio do servidor é apagado
# aqui, mesmo que tenha sido removido lá.

set -u

USUARIO="${1:-jvzanatta}"
REMOTO="$USUARIO@gppd-hpc.inf.ufrgs.br"
BASE="prog_par/mpi-2d-waves-sim"   # relativo ao home no servidor
LOCAL="$(cd "$(dirname "$0")" && pwd)"

for PASTA in dados logs; do
  echo "=== $PASTA/ ==="
  rsync -av --progress "$REMOTO:$BASE/$PASTA/" "$LOCAL/$PASTA/" \
    || echo "($PASTA/ ainda não existe no servidor)"
  echo
done
