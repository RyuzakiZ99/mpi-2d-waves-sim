#!/bin/bash
# Valida versões MPI contra o sequencial, localmente.
# Uso: scripts/valida.sh exe/mpi_ia [exe/mpi_opt ...]    (ou: make valida)
#
# Para cada N, PASSOS e número de processos P, confere que:
#   - o programa termina sem erro e imprime exatamente uma linha CSV;
#   - versao, N, passos e np da linha estão certos;
#   - soma e soma_abs batem com as do sequencial (a ordem da soma muda com P,
#     então a tolerância é 1e-10 relativa a soma_abs);
#   - a malha final é igual à do sequencial (scripts/compara_malhas.py).
# Confere também os valores padrão (sem argumentos) e a recusa de argumentos
# inválidos. Sai com 0 só se tudo passar.

set -u

RAIZ="$(cd "$(dirname "$0")/.." && pwd)"
SEQ="$RAIZ/exe/seq"
COMPARA="$RAIZ/scripts/compara_malhas.py"
MPIRUN=(mpirun --oversubscribe)   # P pode passar do número de núcleos daqui

# N:PASSOS. N = 3, 4 e 5 têm 1 a 3 linhas internas, menos que vários P abaixo.
# Dá para trocar pelo ambiente, ex.: CASOS="40:300" PROCS="1 3" scripts/valida.sh ...
CASOS="${CASOS:-3:10 4:25 5:50 40:300 201:500 500:200 1024:100}"
PROCS="${PROCS:-1 2 3 4 7 8}"

if [ $# -eq 0 ]; then
  echo "Uso: $0 exe/mpi_ia [exe/mpi_opt ...]" >&2
  exit 2
fi
[ -x "$SEQ" ] || { echo "Falta $SEQ: rode make" >&2; exit 2; }

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

total=0
falhas=0

falha() {
  echo "  FALHA  $1"
  falhas=$((falhas + 1))
}

# confere_csv LINHA VERSAO N PASSOS P LINHA_SEQ: imprime o motivo se não bater
confere_csv() {
  local v n passos p tempo soma soma_abs resto
  IFS=, read -r v n passos p tempo soma soma_abs resto <<< "$1"
  local s_soma s_abs
  IFS=, read -r _ _ _ _ _ s_soma s_abs <<< "$6"
  [ "$v,$n,$passos,$p" = "$2,$3,$4,$5" ] || { echo "campos '$v,$n,$passos,$p', esperado '$2,$3,$4,$5'"; return; }
  [ -z "$resto" ] || { echo "colunas a mais: '$resto'"; return; }
  awk -v a="$soma" -v b="$s_soma" -v c="$soma_abs" -v d="$s_abs" 'BEGIN {
        tol = 1e-10 * (d > 0 ? d : 1)
        e1 = a - b; if (e1 < 0) e1 = -e1
        e2 = c - d; if (e2 < 0) e2 = -e2
        if (e1 > tol || e2 > tol) printf "soma %s / %s, esperado %s / %s\n", a, c, b, d
      }'
}

for BIN in "$@"; do
  [ -x "$BIN" ] || { echo "Não encontrei $BIN" >&2; exit 2; }
  VERSAO="$(basename "$BIN")"
  echo "=== $VERSAO ==="

  for caso in $CASOS; do
    n=${caso%:*}
    passos=${caso#*:}
    "$SEQ" "$n" "$passos" "$TMP/seq.bin" > "$TMP/seq.csv"
    linha_seq="$(cat "$TMP/seq.csv")"

    for p in $PROCS; do
      total=$((total + 1))
      rotulo="N=$n passos=$passos P=$p"
      rm -f "$TMP/mpi.bin"
      if ! "${MPIRUN[@]}" -np "$p" "$BIN" "$n" "$passos" "$TMP/mpi.bin" > "$TMP/mpi.csv" 2> "$TMP/mpi.err"; then
        falha "$rotulo: terminou com erro: $(head -c 300 "$TMP/mpi.err")"
        continue
      fi
      linhas=$(wc -l < "$TMP/mpi.csv")
      if [ "$linhas" -ne 1 ]; then
        falha "$rotulo: imprimiu $linhas linhas em vez de 1"
        continue
      fi
      motivo="$(confere_csv "$(cat "$TMP/mpi.csv")" "$VERSAO" "$n" "$passos" "$p" "$linha_seq")"
      if [ -n "$motivo" ]; then
        falha "$rotulo: CSV: $motivo"
        continue
      fi
      if ! malha="$(python3 "$COMPARA" "$TMP/seq.bin" "$TMP/mpi.bin" 2>&1)"; then
        falha "$rotulo: malha: $malha"
        continue
      fi
      echo "  ok     $rotulo: ${malha#*: }"
    done
  done

  # Valores padrão: sem argumentos, deve rodar N = 40 e PASSOS = 300
  total=$((total + 1))
  "$SEQ" > "$TMP/seq.csv"
  if "${MPIRUN[@]}" -np 3 "$BIN" > "$TMP/mpi.csv" 2> "$TMP/mpi.err"; then
    motivo="$(confere_csv "$(cat "$TMP/mpi.csv")" "$VERSAO" 40 300 3 "$(cat "$TMP/seq.csv")")"
    if [ -n "$motivo" ]; then falha "sem argumentos: $motivo"; else echo "  ok     sem argumentos: N=40 passos=300"; fi
  else
    falha "sem argumentos: terminou com erro"
  fi

  # Argumentos inválidos: deve sair com erro, como o sequencial
  for args in "2" "abc" "100 0" "10 10 x.bin extra"; do
    total=$((total + 1))
    # shellcheck disable=SC2086
    if "${MPIRUN[@]}" -np 2 "$BIN" $args > /dev/null 2>&1; then
      falha "argumentos '$args': aceitou, devia recusar"
    else
      echo "  ok     argumentos '$args': recusados"
    fi
  done
done

echo
if [ "$falhas" -eq 0 ]; then
  echo "Tudo certo: $total verificações."
else
  echo "$falhas de $total verificações falharam."
  exit 1
fi
