#!/bin/bash
# Roda uma bateria de medições dentro de um job do Slurm e grava uma linha
# CSV por execução. É chamado pelos scripts em slurm/; não rode no frontend.
#
# Configuração por variáveis de ambiente (padrão entre parênteses):
#   VERSOES   versões a medir (seq e todas as mpi_* que têm código em src/;
#             as que não existirem são puladas, e seq só roda em jobs de 1 nó)
#   TAMANHOS  valores de N ("1024 2048 4096 8192")
#   PASSOS    passos de tempo (1000)
#   REPS      repetições de cada configuração (5)
#   PROCS     números de processos (1 nó: "1 2 4 8 16 20"; K nós: "10K 20K")
#   BINDS     como fixar os processos nos núcleos ("socket"):
#               none    --bind-to none (como no exemplo da documentação do PCAD)
#               core    --bind-to core --map-by core
#               socket  --bind-to core --map-by socket
#             O piloto (job 845768) escolheu socket: menor tempo e desvio de
#             0,3-0,5%, contra 5-6% sem bind. Com core, P=4 fica todo num
#             processador e usa só metade da banda de memória do nó.
#   SAIDA     arquivo CSV (dados/<nome do job>_<K>nos_<id>.csv)
#   MPI_REDE  flags de rede do mpirun (as da documentação do PCAD)
#   LIMITE    segundos por execução antes de desistir dela (1800)
#   PERFIL    1 para medir o tempo em MPI de cada rank com a biblioteca
#             scripts/perfil_mpi.c; grava <SAIDA sem .csv>_perfil.csv (0)
#
# Com K nós e P processos, cada nó recebe P/K processos, em blocos de ranks
# consecutivos. A cada repetição, a ordem das configurações é sorteada (com
# semente fixa), para que variações lentas da máquina não caiam sempre sobre
# a mesma versão.

set -u
cd "$(dirname "$0")/.." || exit 1

JOB="${SLURM_JOB_ID:?rode dentro de um job do Slurm (sbatch slurm/...)}"
mapfile -t NOS < <(scontrol show hostnames "$SLURM_JOB_NODELIST")
K=${#NOS[@]}
[ "$K" -ge 1 ] || { echo "Não consegui a lista de nós do job (scontrol)" >&2; exit 1; }

if [ -z "${VERSOES:-}" ]; then
  VERSOES=seq
  for f in src/mpi_*_2d_waves_sim.c; do
    [ -e "$f" ] || continue
    f="${f#src/}"
    VERSOES+=" ${f%_2d_waves_sim.c}"
  done
fi
TAMANHOS="${TAMANHOS:-1024 2048 4096 8192}"
PASSOS="${PASSOS:-1000}"
REPS="${REPS:-5}"
if [ "$K" -eq 1 ]; then
  PROCS="${PROCS:-1 2 4 8 16 20}"
else
  PROCS="${PROCS:-$((10 * K)) $((20 * K))}"
fi
BINDS="${BINDS:-socket}"
SAIDA="${SAIDA:-dados/${SLURM_JOB_NAME:-job}_${K}nos_${JOB}.csv}"
if [ -z "${MPI_REDE+definida}" ]; then
  MPI_REDE="--mca btl ^openib --mca oob_tcp_if_include 192.168.30.0/24 --mca btl_tcp_if_include 192.168.30.0/24 --mca btl_base_warn_component_unused 0"
fi
LIMITE="${LIMITE:-1800}"
PERFIL="${PERFIL:-0}"

flags_bind() {
  case "$1" in
    none)   echo "--bind-to none" ;;
    core)   echo "--bind-to core --map-by core" ;;
    socket) echo "--bind-to core --map-by socket" ;;
    *)      return 1 ;;
  esac
}

# --- Conferências antes de gastar tempo de máquina -------------------------
for b in $BINDS; do
  flags_bind "$b" > /dev/null || { echo "BINDS: modo desconhecido '$b'" >&2; exit 1; }
done
for p in $PROCS; do
  if [ $((p % K)) -ne 0 ]; then
    echo "PROCS: P=$p não se divide igualmente entre $K nós" >&2
    exit 1
  fi
done

# Compila no próprio nó (-march=native), numa pasta só deste job: jobs
# simultâneos não disputam os mesmos binários, e fica registrado o que rodou.
EXE="exe/job_$JOB"
make --no-print-directory EXE="$EXE" all || { echo "Falha na compilação" >&2; exit 1; }
if [ "$PERFIL" = 1 ]; then
  make --no-print-directory EXE="$EXE" perfil || { echo "Falha na compilação do perfil" >&2; exit 1; }
  case "$SAIDA" in
    /*) PERFIL_CSV="${SAIDA%.csv}_perfil.csv" ;;
    *)  PERFIL_CSV="$PWD/${SAIDA%.csv}_perfil.csv" ;;
  esac
fi

ATIVAS=()
for v in $VERSOES; do
  if [ ! -x "$EXE/$v" ]; then
    echo "Pulando $v: não há código para ela em src/" >&2
  elif [ "$v" = seq ] && [ "$K" -gt 1 ]; then
    echo "Pulando seq: só roda em jobs de 1 nó" >&2
  else
    ATIVAS+=("$v")
  fi
done
[ ${#ATIVAS[@]} -gt 0 ] || { echo "Nenhuma versão para medir" >&2; exit 1; }

# Uma linha por configuração: versao N P bind
CONFIGS=()
for v in "${ATIVAS[@]}"; do
  for n in $TAMANHOS; do
    if [ "$v" = seq ]; then
      CONFIGS+=("$v $n 1 -")
    else
      for p in $PROCS; do
        for b in $BINDS; do CONFIGS+=("$v $n $p $b"); done
      done
    fi
  done
done

# --- Registro do ambiente, para o experimento poder ser reproduzido --------
mkdir -p "$(dirname "$SAIDA")"
{
  echo "# Ambiente do job $JOB, $(date -Is)"
  echo "nós: ${NOS[*]}"
  echo
  echo "## Configuração"
  for var in VERSOES TAMANHOS PASSOS REPS PROCS BINDS LIMITE PERFIL MPI_REDE; do echo "$var=${!var}"; done
  echo
  echo "## Fontes (md5)"
  md5sum src/*.c
  echo
  echo "## Compilação"
  grep -E '^(CFLAGS|LDLIBS) ' Makefile
  gcc --version | head -1
  mpicc --version | head -1
  mpirun --version | head -1
  echo
  echo "## Job"
  scontrol show job "$JOB"
  echo
  echo "## CPU do nó $(hostname)"
  lscpu
} > "${SAIDA%.csv}_ambiente.txt" 2>&1

[ -s "$SAIDA" ] || echo "job,nos,proc_por_no,bind,rep,inicio,versao,N,passos,np,tempo_s,soma,soma_abs" > "$SAIDA"

HOSTS="$(mktemp)"
trap 'rm -f "$HOSTS"' EXIT

# Onde cada processo fica em cada modo de bind, com o maior P da lista
if [[ " ${ATIVAS[*]} " == *" mpi_"* ]]; then
  p_max=$(printf '%s\n' $PROCS | sort -n | tail -n 1)
  for h in "${NOS[@]}"; do echo "$h slots=$((p_max / K))"; done > "$HOSTS"
  for b in $BINDS; do
    echo
    echo "## Posição dos processos: bind=$b, P=$p_max"
    # shellcheck disable=SC2046,SC2086
    timeout 120 mpirun $MPI_REDE $(flags_bind "$b") --report-bindings -np "$p_max" --hostfile "$HOSTS" true < /dev/null 2>&1
  done >> "${SAIDA%.csv}_ambiente.txt"
fi

# --- Medições ---------------------------------------------------------------

total=$(( ${#CONFIGS[@]} * REPS ))
feito=0
gravadas=0
echo "$total execuções: ${#CONFIGS[@]} configurações x $REPS repetições, em $K nó(s): ${NOS[*]}"

for rep in $(seq 1 "$REPS"); do
  # yes "$rep" é a semente: a mesma ordem sorteada em toda nova execução
  while read -r v n p b; do
    feito=$((feito + 1))
    inicio="$(date -Is)"
    if [ "$v" = seq ]; then
      nos=1
      por_no=1
      linha="$(timeout "$LIMITE" "$EXE/seq" "$n" "$PASSOS" < /dev/null | tail -n 1)"
    else
      nos=$K
      por_no=$((p / K))
      for h in "${NOS[@]}"; do echo "$h slots=$por_no"; done > "$HOSTS"
      perfil=()
      if [ "$PERFIL" = 1 ]; then
        perfil=(-x LD_PRELOAD="$PWD/$EXE/libperfil_mpi.so" -x PERFIL_SAIDA="$PERFIL_CSV"
                -x PERFIL_CABECALHO="job,nos,proc_por_no,bind,rep,versao,N,passos,np"
                -x PERFIL_ROTULO="$JOB,$nos,$por_no,$b,$rep,$v,$n,$PASSOS,$p")
      fi
      # < /dev/null: o mpirun repassa o stdin, e engoliria a lista do laço
      # shellcheck disable=SC2046,SC2086
      linha="$(timeout "$LIMITE" mpirun $MPI_REDE $(flags_bind "$b") "${perfil[@]}" -np "$p" --hostfile "$HOSTS" \
               "$EXE/$v" "$n" "$PASSOS" < /dev/null | tail -n 1)"
    fi

    if [[ "$linha" == "$v,"* ]]; then
      echo "$JOB,$nos,$por_no,$b,$rep,$inicio,$linha" >> "$SAIDA"
      gravadas=$((gravadas + 1))
      printf '[%d/%d] %-7s N=%-5s P=%-3s bind=%-6s rep=%s: %s s\n' \
             "$feito" "$total" "$v" "$n" "$p" "$b" "$rep" "$(cut -d, -f5 <<< "$linha")"
    else
      echo "[$feito/$total] FALHOU: $v N=$n P=$p bind=$b rep=$rep" | tee /dev/stderr
    fi
  done < <(printf '%s\n' "${CONFIGS[@]}" | shuf --random-source=<(yes "$rep"))
done

echo "Fim: $gravadas de $total execuções gravadas em $SAIDA"
[ "$gravadas" -eq "$total" ]
