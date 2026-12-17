#!/bin/bash
# Envia o projeto para o PCAD. Uso: ./send_pcad.sh [usuario] [opções do rsync]
#   ./send_pcad.sh                  envia com o usuário padrão
#   ./send_pcad.sh jvzanatta -n     simulação: mostra o que seria enviado
#                                   e apagado, sem mudar nada
#
# Existe porque colar o rsync com seus excludes no terminal vinha quebrando:
# as barras de continuação e as aspas se perdiam.

set -u

USUARIO="${1:-jvzanatta}"
ORIGEM="$(cd "$(dirname "$0")" && pwd)/"
DESTINO="$USUARIO@gppd-hpc.inf.ufrgs.br:~/prog_par/mpi-2d-waves-sim/"

# --delete deixa o servidor igual ao local, mas nunca apaga o que está
# excluído. Por isso tudo o que nasce no servidor precisa estar na lista:
#   dados/*  resultados brutos dos experimentos (trazidos por fetch_pcad.sh)
#   logs/*   saída e erro dos jobs do Slurm
#   exe/     binários, compilados no nó da hype com -march=native
#   *.out, *.err, nodes.*  logs e machinefiles de jobs rodados fora de logs/
# Em dados/ e logs/ só o conteúdo é excluído: as pastas em si são enviadas,
# porque o Slurm não cria logs/ sozinho e o job falharia sem ela.
rsync -av --progress --delete \
  --exclude='.git/' \
  --exclude='/dados/*' \
  --exclude='/logs/*' \
  --exclude='/exe/' \
  --exclude='*.out' \
  --exclude='*.err' \
  --exclude='nodes.*' \
  "${@:2}" \
  "$ORIGEM" "$DESTINO"

echo
echo "Enviado. Para submeter:"
echo "  ssh $USUARIO@gppd-hpc.inf.ufrgs.br"
echo "  cd ~/prog_par/mpi-2d-waves-sim/"
