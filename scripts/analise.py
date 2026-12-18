#!/usr/bin/env python3
"""Gera as tabelas e os gráficos da Seção de Resultados do relatório.

Uso:
  python3 scripts/analise.py                  # lê dados/final_*nos_*.csv
  python3 scripts/analise.py ARQ.csv ...      # outros arquivos de tempo

Só usa a biblioteca padrão do Python. Lê os CSVs de tempo gravados por
scripts/experimentos.sh e os _perfil.csv correspondentes (quando existem) e
grava, em docs/relatorio/:

  tabelas/tempos_1no.tex   tempo médio ± desvio padrão em 1 nó, por N e P
  tabelas/tempos_nos.tex   tempo em 1 e em vários nós, por N e distribuição
  figuras/speedup_1no.tex  speedup sobre o sequencial em 1 nó (pgfplots)
  figuras/ganho.tex        ganho T_IA / T_versão, com barras de erro
  figuras/perfil.tex       fração do tempo dentro de MPI (média dos ranks)

As figuras são código pgfplots: o relatório as inclui com \\input e usa os
estilos (cores e marcadores das versões) definidos no preâmbulo. Uma
distribuição entre nós sem nenhum dado (por exemplo, 3 nós) some das tabelas
e dos gráficos; um caso isolado sem dados aparece como "—" na tabela. Basta
rodar de novo quando os dados chegarem.

No fim, imprime um resumo (ganhos, speedups máximos e execuções fora do
padrão) usado para escrever o texto do relatório.
"""
import csv
import glob
import math
import os
import statistics as st
import sys
from collections import defaultdict

RAIZ = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SAIDA = os.path.join(RAIZ, "docs", "relatorio")

TAMANHOS = [1024, 2048, 4096, 8192]
PROCS_1NO = [1, 2, 4, 8, 16, 20]
# Distribuições comparadas entre nós (nós, P total) e configurações do eixo x
# das figuras de ganho e perfil. As que não têm dados ficam de fora.
DIST_NOS_TODAS = [(1, 20), (2, 20), (2, 40), (3, 30), (3, 60)]
EIXO_TODO = [(1, p) for p in PROCS_1NO] + [(2, 20), (2, 40), (3, 30), (3, 60)]

# Preenchidos por monta_eixo() com as configurações que têm dados
DIST_NOS, EIXO, POSICAO, SEPARADORES = [], [], {}, []

MPI = ["mpi_ia", "mpi_opt_mk1", "mpi_opt_mk2"]
ESTILO = {"mpi_ia": "ia", "mpi_opt_mk1": "mkum", "mpi_opt_mk2": "mkdois"}
NOME = {"mpi_ia": r"\ia", "mpi_opt_mk1": r"\mkum", "mpi_opt_mk2": r"\mkdois"}
OTIM = ["mpi_opt_mk1", "mpi_opt_mk2"]

# Uma execução é "fora do padrão" se passa da mediana do grupo por este fator
LIMITE_OUTLIER = 1.25


# ---------------------------------------------------------------------------
# Leitura e estatística

def le_tempos(arquivos):
    grupos = defaultdict(list)          # (nós, versão, N, P) -> [linhas]
    for nome in arquivos:
        with open(nome, newline="") as f:
            for r in csv.DictReader(f):
                p = 1 if r["versao"] == "seq" else int(r["np"])
                grupos[(int(r["nos"]), r["versao"], int(r["N"]), p)].append(r)
    return grupos


def le_perfis(arquivos):
    """%MPI por configuração: média, entre as repetições, do tempo médio
    dos ranks dentro de MPI dividido pelo tempo da execução."""
    execucoes = defaultdict(list)
    for nome in arquivos:
        perfil = nome[:-4] + "_perfil.csv"
        if not os.path.exists(perfil):
            continue
        with open(perfil, newline="") as f:
            for r in csv.DictReader(f):
                execucoes[(r["job"], r["rep"], int(r["nos"]), r["versao"],
                           int(r["N"]), int(r["np"]))].append(r)
    por_config = defaultdict(list)
    for (_, _, nos, versao, n, p), ranks in execucoes.items():
        janela = max(float(r["janela_s"]) for r in ranks)
        mpi = st.mean(float(r["mpi_s"]) for r in ranks)
        por_config[(nos, versao, n, p)].append(100 * mpi / janela)
    return {k: st.mean(v) for k, v in por_config.items()}


class Medida:
    def __init__(self, linhas):
        self.tempos = [float(r["tempo_s"]) for r in linhas]
        self.n = len(self.tempos)
        self.media = st.mean(self.tempos)
        self.dp = st.stdev(self.tempos) if self.n > 1 else 0.0
        self.mediana = st.median(self.tempos)
        self.fora = [(r, float(r["tempo_s"])) for r in linhas
                     if float(r["tempo_s"]) > LIMITE_OUTLIER * self.mediana]


def razao(a, b):
    """a/b com desvio propagado (erros relativos somados em quadratura)."""
    g = a.media / b.media
    rel = math.hypot(a.dp / a.media, b.dp / b.media)
    return g, g * rel


def monta_eixo(med):
    """Posições no eixo x: os P de 1 nó em 1, 2, ..., e cada grupo de vários
    nós depois de um espaço, separado por uma linha vertical."""
    global DIST_NOS, EIXO, POSICAO, SEPARADORES
    tem = lambda nos, p: any((nos, "mpi_ia", n, p) in med for n in TAMANHOS)
    DIST_NOS = [d for d in DIST_NOS_TODAS if tem(*d)]
    EIXO = [c for c in EIXO_TODO if tem(*c)]
    POSICAO, SEPARADORES = {}, []
    x = 0.0
    for k, nos in enumerate(sorted({c[0] for c in EIXO})):
        if k:
            SEPARADORES.append(x + 0.75)
            x += 0.5
        for c in (c for c in EIXO if c[0] == nos):
            x += 1
            POSICAO[c] = x


# ---------------------------------------------------------------------------
# Formatação

def num(x, casas):
    return f"{x:.{casas}f}".replace(".", ",")


def casas_para(x):
    return 3 if x < 10 else (2 if x < 100 else 1)


def tempo_tex(m, marca=True):
    if m is None:
        return "—"
    c = casas_para(m.media)
    s = f"{num(m.media, c)} $\\pm$ {num(m.dp, c)}"
    if marca and m.fora:
        s += r"\textsuperscript{\dag}"
    return s


def ganho_tex(m_ia, m_v):
    if m_ia is None or m_v is None:
        return "—"
    return num(m_ia.media / m_v.media, 2)


def grava(caminho, texto):
    os.makedirs(os.path.dirname(caminho), exist_ok=True)
    with open(caminho, "w") as f:
        f.write(texto)
    print(f"gravado {os.path.relpath(caminho, RAIZ)}")


CABECALHO = "% Gerado por scripts/analise.py a partir de dados/. Não editar à mão.\n"


# ---------------------------------------------------------------------------
# Tabelas

def tabela_1no(med):
    linhas = [CABECALHO,
              r"\small",
              r"\begin{tabular}{rr r rrr rr}",
              r"\toprule",
              r" & & & \multicolumn{3}{c}{Tempo das versões MPI (s)} & "
              r"\multicolumn{2}{c}{Ganho} \\",
              r"\cmidrule(lr){4-6} \cmidrule(lr){7-8}",
              r"$N$ & $P$ & Seq. (s) & IA & \mkum & \mkdois & "
              r"$G_{\text{mk1}}$ & $G_{\text{mk2}}$ \\",
              r"\midrule"]
    for i, n in enumerate(TAMANHOS):
        if i:
            linhas.append(r"\addlinespace")
        for j, p in enumerate(PROCS_1NO):
            seq = tempo_tex(med.get((1, "seq", n, 1))) if p == 1 else ""
            m = {v: med.get((1, v, n, p)) for v in MPI}
            celulas = [str(n) if j == 0 else "", str(p), seq]
            celulas += [tempo_tex(m[v]) for v in MPI]
            celulas += [ganho_tex(m["mpi_ia"], m[v]) for v in OTIM]
            linhas.append(" & ".join(celulas) + r" \\")
    linhas += [r"\bottomrule", r"\end{tabular}", ""]
    return "\n".join(linhas)


def tabela_nos(med):
    linhas = [CABECALHO,
              r"\small",
              r"\begin{tabular}{rc rrr rr}",
              r"\toprule",
              r" & & \multicolumn{3}{c}{Tempo (s)} & \multicolumn{2}{c}{Ganho} \\",
              r"\cmidrule(lr){3-5} \cmidrule(lr){6-7}",
              r"$N$ & Nós $\times$ proc. & IA & \mkum & \mkdois & "
              r"$G_{\text{mk1}}$ & $G_{\text{mk2}}$ \\",
              r"\midrule"]
    for i, n in enumerate(TAMANHOS):
        if i:
            linhas.append(r"\addlinespace")
        for j, (nos, p) in enumerate(DIST_NOS):
            m = {v: med.get((nos, v, n, p)) for v in MPI}
            celulas = [str(n) if j == 0 else "", f"{nos} $\\times$ {p // nos}"]
            celulas += [tempo_tex(m[v]) for v in MPI]
            celulas += [ganho_tex(m["mpi_ia"], m[v]) for v in OTIM]
            linhas.append(" & ".join(celulas) + r" \\")
    linhas += [r"\bottomrule", r"\end{tabular}", ""]
    return "\n".join(linhas)


# ---------------------------------------------------------------------------
# Figuras (pgfplots, estilos no preâmbulo do relatório)

def grupo_2x2(nome_legenda, opcoes_eixo, paineis, legenda):
    """paineis: lista de (título, [linhas \\addplot ...]) na ordem dos N."""
    s = [CABECALHO,
         r"\begin{tikzpicture}",
         r"\begin{groupplot}[group style={group size=2 by 2,",
         r"    horizontal sep=1.4cm, vertical sep=1.9cm},",
         r"  base, width=0.5\linewidth, height=5.2cm,"]
    s += ["  " + o + "," for o in opcoes_eixo]
    s.append("]")
    for k, (titulo, plots) in enumerate(paineis):
        extra = f", legend to name={nome_legenda}, {legenda}" if k == 0 else ""
        s.append(f"\\nextgroupplot[title={{{titulo}}}{extra}]")
        s += plots
    s += [r"\end{groupplot}", r"\end{tikzpicture}", "",
          r"\smallskip", f"\\ref{{{nome_legenda}}}", ""]
    return "\n".join(s)


def coords(pontos):
    return " ".join(f"({x:g},{y:.4f})" for x, y in pontos)


def coords_erro(pontos):
    return " ".join(f"({x:g},{y:.4f}) +- (0,{e:.4f})" for x, y, e in pontos)


def com_quebras(pontos):
    """Insere um ponto nan entre grupos de nós, para a linha não ligar
    configurações de grupos diferentes."""
    saida, anterior = [], None
    for x, *resto in pontos:
        if anterior is not None and any(anterior < s < x for s in SEPARADORES):
            saida.append((anterior + 0.5, float("nan")) + tuple(0.0 for _ in resto[1:]))
        saida.append((x, *resto))
        anterior = x
    return saida


def limites_x(configs):
    xs = [POSICAO[c] for c in configs]
    return min(xs) - 0.7, max(xs) + 0.7


def eixo_configuracoes(configs, rotulo_y, ymin, ymax, ytick=None):
    xs = [POSICAO[c] for c in configs]
    rotulos = [str(p) for _, p in configs]
    xmin, xmax = limites_x(configs)
    opcoes = [
        f"xmin={xmin:g}, xmax={xmax:g}, ymin={ymin}, ymax={ymax}",
        "xtick={" + ",".join(f"{x:g}" for x in xs) + "}",
        "xticklabels={" + ",".join(rotulos) + "}",
        "xlabel={$P$ (total de processos)}",
        f"ylabel={{{rotulo_y}}}",
        "unbounded coords=jump",
        "xmajorgrids=false",
        "clip=false",
    ]
    if ytick:
        opcoes.append("ytick={" + ytick + "}")
    return opcoes


def marcas_grupos(configs, ymin, ymax):
    s = [f"\\draw[separador] (axis cs:{x:g},{ymin}) -- (axis cs:{x:g},{ymax});"
         for x in SEPARADORES]
    # o rótulo de cada grupo fica no centro das posições que aparecem no eixo
    for nos in sorted({c[0] for c in configs}):
        xs = [POSICAO[c] for c in configs if c[0] == nos]
        t = "1 nó" if nos == 1 else f"{nos} nós"
        s.append(f"\\node[rotulo grupo] at (axis cs:{(xs[0] + xs[-1]) / 2:g},{ymax}) {{{t}}};")
    return s


def figura_speedup(med):
    paineis = []
    for n in TAMANHOS:
        seq = med.get((1, "seq", n, 1))
        plots = [r"\addplot[ideal, forget plot] coordinates {(1,1) (20,20)};"]
        for v in MPI:
            pts = [(p, seq.media / med[(1, v, n, p)].media)
                   for p in PROCS_1NO if seq and (1, v, n, p) in med]
            plots.append(f"\\addplot[{ESTILO[v]}] coordinates {{{coords(pts)}}};")
        paineis.append((f"$N = {n}$", plots))
    opcoes = ["xmin=0, xmax=21, ymin=0, ymax=21",
              "xtick={1,2,4,8,16,20}", "ytick={0,4,8,12,16,20}",
              "xlabel={$P$}", "ylabel={Speedup}"]
    legenda = "legend columns=3, legend entries={" + ",".join(NOME[v] for v in MPI) + "}"
    return grupo_2x2("legenda-speedup", opcoes, paineis, legenda)


def figura_ganho(med):
    ymin, ymax = 0.4, 1.8
    xmin, xmax = limites_x(EIXO)
    paineis = []
    for n in TAMANHOS:
        plots = [f"\\addplot[referencia, forget plot] coordinates "
                 f"{{({xmin:g},1) ({xmax:g},1)}};"]
        for v in OTIM:
            pts = []
            for c in EIXO:
                nos, p = c
                a, b = med.get((nos, "mpi_ia", n, p)), med.get((nos, v, n, p))
                if a and b:
                    pts.append((POSICAO[c], *razao(a, b)))
            plots.append(f"\\addplot[{ESTILO[v]}, barras de erro] coordinates "
                         f"{{{coords_erro(com_quebras(pts))}}};")
        plots += marcas_grupos(EIXO, ymin, ymax)
        paineis.append((f"$N = {n}$", plots))
    opcoes = eixo_configuracoes(EIXO, r"Ganho $T_{\text{IA}}/T_{\text{versão}}$",
                                ymin, ymax, "0.4,0.6,...,1.8")
    legenda = ("legend columns=2, legend entries={"
               + ",".join(NOME[v] for v in OTIM) + "}")
    return grupo_2x2("legenda-ganho", opcoes, paineis, legenda)


def figura_perfil(perf):
    ymin, ymax = 0, 100
    configs = [c for c in EIXO if c[1] > 1]      # com P = 1 não há MPI
    paineis = []
    for n in TAMANHOS:
        plots = []
        for v in MPI:
            pts = [(POSICAO[c], perf[(c[0], v, n, c[1])])
                   for c in configs if (c[0], v, n, c[1]) in perf]
            plots.append(f"\\addplot[{ESTILO[v]}] coordinates "
                         f"{{{coords(com_quebras(pts))}}};")
        plots += marcas_grupos(configs, ymin, ymax)
        paineis.append((f"$N = {n}$", plots))
    opcoes = eixo_configuracoes(configs, r"Tempo em MPI (\%)", ymin, ymax, "0,20,...,100")
    legenda = "legend columns=3, legend entries={" + ",".join(NOME[v] for v in MPI) + "}"
    return grupo_2x2("legenda-perfil", opcoes, paineis, legenda)


# ---------------------------------------------------------------------------
# Resumo para o texto

def resumo(med, perf):
    print("\n== Ganho T_IA / T_versão (média; entre parênteses, com medianas)")
    for v in OTIM:
        print(f"-- {v}")
        for n in TAMANHOS:
            itens = []
            for nos, p in EIXO:
                a, b = med.get((nos, "mpi_ia", n, p)), med.get((nos, v, n, p))
                if a and b:
                    g = a.media / b.media
                    gm = a.mediana / b.mediana
                    txt = f"{nos}x{p}:{g:.2f}"
                    if abs(gm - g) > 0.03:
                        txt += f"({gm:.2f})"
                    itens.append(txt)
            print(f"   N={n:5d}  " + "  ".join(itens))

    print("\n== Faixa do ganho da mk1 por grupo (médias)")
    for rotulo, filtro in [
        ("N >= 4096, 1 nó, P >= 2", lambda nos, n, p: nos == 1 and n >= 4096 and p >= 2),
        ("N >= 4096, vários nós", lambda nos, n, p: nos > 1 and n >= 4096),
        ("N = 2048, 1 nó, P >= 2", lambda nos, n, p: nos == 1 and n == 2048 and p >= 2),
        ("N = 1024, 1 nó, P >= 2", lambda nos, n, p: nos == 1 and n == 1024 and p >= 2),
        ("P = 1 (todos os N)", lambda nos, n, p: p == 1),
        ("N = 1024, vários nós", lambda nos, n, p: nos > 1 and n == 1024),
        ("N = 2048, vários nós", lambda nos, n, p: nos > 1 and n == 2048),
    ]:
        gs = [med[(nos, "mpi_ia", n, p)].media / med[(nos, "mpi_opt_mk1", n, p)].media
              for (nos, v, n, p) in med if v == "mpi_ia" and filtro(nos, n, p)
              and (nos, "mpi_opt_mk1", n, p) in med]
        if gs:
            geo = math.exp(st.mean(math.log(g) for g in gs))
            print(f"   {rotulo:28} {len(gs):2d} casos: {min(gs):.2f} a {max(gs):.2f}, "
                  f"média geométrica {geo:.2f}")

    print("\n== Speedup máximo sobre o sequencial (média)")
    for n in TAMANHOS:
        seq = med.get((1, "seq", n, 1))
        if not seq:
            continue
        itens = []
        for v in MPI:
            cand = [(seq.media / m.media, nos, p) for (nos, vv, nn, p), m in med.items()
                    if vv == v and nn == n]
            cand1 = [c for c in cand if c[1] == 1]
            s1 = max(cand1)
            s = max(cand)
            itens.append(f"{v}: 1 nó {s1[0]:.1f} (P={s1[2]}), geral {s[0]:.1f} "
                         f"({s[1]}x{s[2] // s[1]})")
        print(f"   N={n:5d}  seq {seq.media:7.2f} s | " + " | ".join(itens))

    print("\n== P = 1 contra o sequencial (T_seq / T_P=1)")
    for n in TAMANHOS:
        seq = med.get((1, "seq", n, 1))
        if seq:
            print(f"   N={n:5d}  " + "  ".join(
                f"{v}: {seq.media / med[(1, v, n, 1)].media:.2f}"
                for v in MPI if (1, v, n, 1) in med))

    print(f"\n== Execuções acima de {LIMITE_OUTLIER:.2f}x a mediana da configuração")
    total = sum(m.n for m in med.values())
    fora = [(k, r, t, m.mediana) for k, m in med.items() for r, t in m.fora]
    for (nos, v, n, p), r, t, mediana in sorted(fora, key=lambda x: x[1]["inicio"]):
        print(f"   {r['inicio']}  {nos} nó(s) {v:12} N={n:5d} P={p:3d} rep={r['rep']}: "
              f"{t:.3f} s (mediana {mediana:.3f} s, +{100 * (t / mediana - 1):.0f}%)")
    print(f"   {len(fora)} de {total} execuções")

    faltando = [(nos, n, p) for n in TAMANHOS for nos, p in DIST_NOS_TODAS
                if (nos, "mpi_ia", n, p) not in med]
    if faltando:
        print("\nAVISO: sem dados (omitidos das tabelas e gráficos) para " + ", ".join(
            f"{nos} nó(s) P={p} N={n}" for nos, n, p in faltando))


def main():
    arquivos = sys.argv[1:] or sorted(
        f for f in glob.glob(os.path.join(RAIZ, "dados", "final_*nos_*.csv"))
        if not f.endswith("_perfil.csv"))
    if not arquivos:
        raise SystemExit("Nenhum arquivo de dados encontrado")
    print("lendo " + ", ".join(os.path.relpath(a, RAIZ) for a in arquivos))
    med = {k: Medida(v) for k, v in le_tempos(arquivos).items()}
    perf = le_perfis(arquivos)
    monta_eixo(med)

    grava(os.path.join(SAIDA, "tabelas", "tempos_1no.tex"), tabela_1no(med))
    grava(os.path.join(SAIDA, "tabelas", "tempos_nos.tex"), tabela_nos(med))
    grava(os.path.join(SAIDA, "figuras", "speedup_1no.tex"), figura_speedup(med))
    grava(os.path.join(SAIDA, "figuras", "ganho.tex"), figura_ganho(med))
    grava(os.path.join(SAIDA, "figuras", "perfil.tex"), figura_perfil(perf))
    resumo(med, perf)


if __name__ == "__main__":
    main()
