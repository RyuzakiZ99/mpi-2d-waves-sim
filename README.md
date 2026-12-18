# Simulação da equação da onda 2D com MPI

Trabalho 3 de Programação Paralela: paralelizar com MPI uma simulação da
equação da onda em 2D (diferenças finitas, stencil de 5 pontos) e superar o
desempenho de uma versão MPI gerada por IA. Os experimentos rodam na partição
Hype do PCAD. O enunciado está em `docs/Trabalho 3-1.pdf`, e o relatório, em
`docs/relatorio/relatorio.pdf`.

| Versão | Arquivo | Papel |
|---|---|---|
| `seq` | `src/seq_2d_waves_sim.c` | sequencial, referência de tempo e de resultado |
| `mpi_ia` | `src/mpi_ia_2d_waves_sim.c` | gerada pelo Gemini Hydrogen 4, usada sem alterações |
| `mpi_opt_mk1` | `src/mpi_opt_mk1_2d_waves_sim.c` | **versão otimizada final**: atualização no lugar, com duas malhas |
| `mpi_opt_mk2` | `src/mpi_opt_mk2_2d_waves_sim.c` | tentativa com halo profundo, medida e descartada (relatório, Seção 6.2) |

As quatro produzem a mesma malha final, idêntica bit a bit.

## Conteúdo

```
src/                código das versões
docs/prompts.txt    ferramenta de IA, prompt usado e resposta da IA
docs/relatorio/     relatório (LaTeX e PDF)
Makefile            compilação, validação, perfil e relatório
scripts/
  valida.sh         confere as versões MPI contra o sequencial
  compara_malhas.py compara duas malhas finais gravadas em binário
  experimentos.sh   roda as medições dentro de um job do Slurm
  perfil_mpi.c      biblioteca PMPI que mede o tempo em MPI de cada processo
  resumo_perfil.py  resume os CSVs de tempo e de perfil em uma tabela
  analise.py        gera as tabelas e os gráficos do relatório
slurm/
  experimentos.slurm  job das medições (1, 2 ou 3 nós)
  piloto.slurm        job piloto (calibração e escolha do bind)
dados/              dados brutos: CSVs e descrição do ambiente de cada job
logs/               saída e erro de cada job
send_pcad.sh        envia o projeto para o PCAD
fetch_pcad.sh       traz dados/ e logs/ do PCAD
```

## Requisitos

- GCC com suporte a `-std=gnu11` e Open MPI (`mpicc` e `mpirun`).
- Python 3, só com a biblioteca padrão, para a validação, os resumos e os
  gráficos.
- `latexmk` e uma distribuição TeX com `pgfplots`, só para compilar o
  relatório.

Testado no PCAD com GCC 12.2.0 e Open MPI 4.1.4, e localmente com GCC 13.3.0 e
Open MPI 4.1.6.

## Compilação

```bash
make            # seq e todas as versões MPI em src/
make valida     # compila e confere as versões MPI contra o sequencial
make visual     # sequencial com a animação no terminal (exe/seq_visual)
make perfil     # biblioteca de perfil (exe/libperfil_mpi.so)
make analise    # tabelas e gráficos do relatório, a partir de dados/
make relatorio  # make analise e compila docs/relatorio/relatorio.pdf
make clean      # apaga os binários
```

- Todas as versões usam as mesmas opções: `-O3 -march=native -std=gnu11 -Wall -Wextra`.
- Cada arquivo `src/mpi_<nome>_2d_waves_sim.c` vira `exe/mpi_<nome>`.
- `-march=native` gera código para a CPU da máquina que compila. Por isso, no
  PCAD a compilação acontece dentro de cada job, no próprio nó da Hype.
- Para compilar em outra pasta: `make EXE=outra/pasta`.

## Execução

```bash
./exe/seq [N] [PASSOS] [arquivo_malha]
mpirun -np P ./exe/mpi_opt_mk1 [N] [PASSOS] [arquivo_malha]
```

| Argumento | Significado | Padrão |
|---|---|---|
| `N` | tamanho da malha N x N (de 3 a 100000) | 40 |
| `PASSOS` | passos de tempo | 300 |
| `arquivo_malha` | opcional: grava a malha final em binário (N\*N doubles, ordem por linhas) | — |

Todas as versões aceitam os mesmos argumentos. A `mpi_opt_mk2` aceita também
um quarto argumento opcional, a profundidade `K` do halo, usado só em testes.
Sem ele, `K` é escolhido pelo próprio programa.

Cada execução imprime uma linha CSV, só no rank 0:

```
versao,N,passos,np,tempo_s,soma,soma_abs
```

- `tempo_s` mede só o laço de tempo. Nas versões MPI, a medição começa logo
  depois de um `MPI_Barrier`, e vale o maior tempo entre os processos.
- `soma` e `soma_abs` são `Σu` e `Σ|u|` da malha final, para conferência rápida.

Exemplo:

```bash
mpirun -np 4 ./exe/mpi_opt_mk1 4096 1000
```

## Validação

```bash
make valida
```

O script `scripts/valida.sh` roda cada versão MPI com N de 3 a 1024 e P de 1
a 8, incluindo P maior que o número de linhas internas e N não divisível por
P. Em cada caso, ele confere:

- o formato da linha CSV;
- as somas, com tolerância de 1e-10 relativa a `soma_abs`, porque a ordem da
  soma muda com P;
- a malha final célula a célula, contra a do sequencial;
- os valores padrão e a recusa de argumentos inválidos.

Se tudo passar, a última linha é `Tudo certo: <n> verificações.`

Para comparar duas malhas à mão:

```bash
./exe/seq 1024 100 ref.bin
mpirun -np 4 ./exe/mpi_opt_mk1 1024 100 opt.bin
python3 scripts/compara_malhas.py ref.bin opt.bin    # tolerância opcional; padrão 1e-12
```

## Experimentos no PCAD

O frontend do PCAD não deve rodar simulações nem compilações pesadas. Tudo
roda dentro de jobs do Slurm: o `scripts/experimentos.sh` compila as versões no
próprio nó, em `exe/job_<id>/`, e mede.

### Fluxo

```bash
./send_pcad.sh <usuario>                 # na máquina local; -n como 2º argumento só simula
ssh <usuario>@gppd-hpc.inf.ufrgs.br
cd ~/prog_par/mpi-2d-waves-sim
sbatch ...                               # comandos abaixo, sempre da raiz do projeto
squeue -u $USER                          # acompanhar
./fetch_pcad.sh <usuario>                # de volta na máquina local
```

O `send_pcad.sh` usa `rsync --delete`, mas nunca apaga nem sobrescreve, no
servidor, o conteúdo de `dados/`, `logs/` e `exe/`. O `fetch_pcad.sh` só
acrescenta arquivos localmente.

### Experimentos finais

Estes jobs geram os dados das Seções 7 e 8 do relatório. Todos medem as quatro
versões, com N = 1024, 2048, 4096 e 8192, 1000 passos e 5 repetições.

```bash
PERFIL=1 sbatch -J final -N 1 slurm/experimentos.slurm                # P = 1, 2, 4, 8, 16, 20 (cerca de 2,5 h)
PERFIL=1 sbatch -J final -N 2 -t 01:00:00 slurm/experimentos.slurm   # P = 20, 40 (cerca de 15 min)
PERFIL=1 sbatch -J final -N 3 -t 01:00:00 slurm/experimentos.slurm   # P = 30, 60 (cerca de 15 min)
```

- O sequencial só roda nos jobs de 1 nó.
- Os nós são reservados com exclusividade (`--exclusive`).
- O nó `hype4` esteve indisponível durante todo o trabalho, e raramente os
  outros quatro ficavam livres juntos; por isso, os experimentos usam até 3 nós.

### Configuração do `experimentos.sh`

As variáveis abaixo vão antes do `sbatch`, que as repassa ao job. O padrão
está entre parênteses.

| Variável | Significado |
|---|---|
| `VERSOES` | versões a medir (`seq` e todas as `mpi_*` com código em `src/`) |
| `TAMANHOS` | valores de N (`1024 2048 4096 8192`) |
| `PASSOS` | passos de tempo (`1000`) |
| `REPS` | repetições de cada configuração (`5`) |
| `PROCS` | números de processos (1 nó: `1 2 4 8 16 20`; K nós: `10K 20K`) |
| `BINDS` | posição dos processos: `none`, `core` ou `socket` (`socket`, ou seja, `--bind-to core --map-by socket`) |
| `PERFIL` | `1` para gravar também o perfil de MPI de cada processo (`0`) |
| `SAIDA` | arquivo CSV (`dados/<nome do job>_<K>nos_<id>.csv`) |
| `MPI_REDE` | opções de rede do `mpirun` (TCP na rede `192.168.30.0/24`, sem `openib`) |
| `LIMITE` | segundos por execução antes de desistir dela (`1800`) |

- Com K nós e P processos, cada nó recebe P/K processos, em blocos de ranks
  consecutivos.
- A cada repetição, a ordem das configurações é sorteada, com semente fixa.
- As placas InfiniBand dos nós não têm porta ativa, então a comunicação entre
  nós usa TCP.

### Origem de cada arquivo em `dados/`

| Arquivos | Comando | Uso no relatório |
|---|---|---|
| `piloto_845768_seq`, `piloto_845768_bind` | `sbatch slurm/piloto.slurm` | calibração e escolha do bind (Tabela 2) |
| `ondas_2nos_845769` | `VERSOES=mpi_ia TAMANHOS="1024 4096" BINDS=none REPS=2 sbatch -N 2 -t 00:20:00 slurm/experimentos.slurm` | primeiro teste em 2 nós |
| `diag_1nos_845968` | `VERSOES="seq mpi_ia" REPS=2 PERFIL=1 sbatch -J diag -N 1 -t 01:00:00 slurm/experimentos.slurm` | diagnóstico da IA (Seção 5) |
| `diag_2nos_845969`, `diag_3nos_846006` | `VERSOES=mpi_ia REPS=2 PERFIL=1 sbatch -J diag -N 2` (ou `-N 3`) `-t 00:20:00 slurm/experimentos.slurm` | diagnóstico da IA (Seção 5) |
| `teste_1nos_846051` | `VERSOES="mpi_ia mpi_opt_mk1" TAMANHOS="4096 8192" PROCS="4 8 16 20" REPS=2 PERFIL=1 sbatch -J teste -N 1 -t 00:20:00 slurm/experimentos.slurm` | etapa 1 (Seção 6.1) |
| `teste2_3nos_846054` | `VERSOES="mpi_ia mpi_opt_mk1 mpi_opt_mk2" TAMANHOS="1024 2048" REPS=2 PERFIL=1 sbatch -J teste2 -N 3 -t 00:15:00 slurm/experimentos.slurm` | etapa 2 (Seção 6.2) |
| `teste2_1nos_846055` | `VERSOES="mpi_opt_mk1 mpi_opt_mk2" PROCS=20 REPS=2 PERFIL=1 sbatch -J teste2 -N 1 -t 00:15:00 slurm/experimentos.slurm` | etapa 2 (Seção 6.2) |
| `final_1nos_*`, `final_2nos_*`, `final_3nos_*` | comandos da seção "Experimentos finais" | resultados (Seções 7 e 8) |

No `teste_1nos_846051`, a versão otimizada ainda se chamava `mpi_opt` (e assim
aparece no CSV). O código é o mesmo da atual `mpi_opt_mk1`: trocando o nome de
volta, o md5 do arquivo bate com o que o job registrou.

### Formato dos dados

Cada job grava três arquivos em `dados/`:

- **`<nome>.csv`**: uma linha por execução, com as colunas
  `job,nos,proc_por_no,bind,rep,inicio,versao,N,passos,np,tempo_s,soma,soma_abs`.
- **`<nome>_perfil.csv`** (com `PERFIL=1`): uma linha por processo de cada
  execução. Registra a janela medida, o tempo em MPI e em cálculo, o tempo e o
  número de chamadas por categoria (envio, recepção, espera, barreira...), e as
  mensagens e bytes enviados.
- **`<nome>_ambiente.txt`**: a configuração do job, o md5 dos fontes, as
  opções de compilação, as versões do compilador e do MPI, o `scontrol show
  job`, o `lscpu` do nó e a posição de cada processo (`--report-bindings`).

A saída e os erros do job ficam em `logs/<nome do job>_<id>.out` e `.err`.

## Análise

### Tabelas e gráficos do relatório

```bash
make analise      # só gera as tabelas e os gráficos
make relatorio    # gera e compila docs/relatorio/relatorio.pdf
```

O `scripts/analise.py` usa só a biblioteca padrão do Python. Ele lê
`dados/final_*nos_*.csv` e os `_perfil.csv` correspondentes e grava em
`docs/relatorio/`:

| Arquivo | Conteúdo |
|---|---|
| `tabelas/tempos_1no.tex` | tempo médio ± desvio padrão em 1 nó, por N e P, e o ganho sobre a IA |
| `tabelas/tempos_nos.tex` | tempo em 1, 2 e 3 nós, por N e distribuição (nós × processos por nó) |
| `figuras/speedup_1no.tex` | speedup sobre o sequencial em 1 nó |
| `figuras/ganho.tex` | ganho T_IA / T_versão, com barras de erro |
| `figuras/perfil.tex` | fração do tempo dentro de MPI |

As figuras são código pgfplots, compiladas junto com o relatório. Por isso,
basta o LaTeX, sem matplotlib. No terminal, o script imprime um resumo dos
números usados no texto:
- os ganhos por configuração, com as medianas quando diferem da média;
- os speedups máximos;
- P = 1 contra o sequencial;
- as execuções que ficaram mais de 25% acima da mediana da sua configuração.

Uma configuração sem dados aparece como "—" na tabela e fica de fora do
gráfico.

Para compilar o relatório, é preciso ter o `latexmk` e os pacotes `pgfplots`,
`siunitx` e `babel` (português). No Debian e no Ubuntu, eles vêm em
`texlive-latex-extra`, `texlive-science` e `texlive-lang-portuguese`.

### Resumo do perfil

```bash
python3 scripts/resumo_perfil.py dados/final_*.csv
python3 scripts/resumo_perfil.py dados/final_*.csv --ranks mpi_ia 8192 20 1   # versão, N, P, nós
```

A primeira forma imprime, para cada versão, N, número de nós e P, as médias
entre as repetições:

- tempo ± desvio padrão;
- speedup e eficiência em relação ao sequencial;
- fração do tempo em MPI e em espera;
- desbalanceamento do cálculo;
- inflação do cálculo (tempo de cálculo somado dos processos ÷ tempo
  sequencial);
- bytes enviados por passo.

A forma com `--ranks` detalha cada processo de uma configuração.

### Perfil fora dos jobs

A biblioteca de perfil também funciona fora do `experimentos.sh`, com qualquer
versão:

```bash
make perfil
mpirun -x LD_PRELOAD=$PWD/exe/libperfil_mpi.so -x PERFIL_SAIDA=perfil.csv -np 4 ./exe/mpi_ia 4096 1000
```

Passe a biblioteca sempre com `-x LD_PRELOAD=...`. Se ela for exportada no
shell, o próprio `mpirun` a carrega e falha.
