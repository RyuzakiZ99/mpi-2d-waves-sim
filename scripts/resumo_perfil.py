#!/usr/bin/env python3
"""Resume as medições de diagnóstico (tempos + perfil de MPI por rank).

Uso:
  python3 scripts/resumo_perfil.py dados/diag_*.csv
  python3 scripts/resumo_perfil.py dados/diag_*.csv --ranks VERSAO N P NOS

Aceita os dois tipos de CSV gravados por scripts/experimentos.sh e separa
pelo cabeçalho: os de tempo (um por execução, com tempo_s) e os de perfil
(<nome>_perfil.csv, uma linha por rank). O speedup usa a média do seq no
mesmo N, se houver seq entre os arquivos.

Colunas da tabela (médias entre as repetições):
  tempo     maior janela entre os ranks, igual ao tempo_s do programa
  speedup   tempo do seq / tempo; efic = speedup / P
  %mpi      fração do tempo que um rank passa dentro de funções MPI (média)
  %espera   a parte de %mpi gasta em MPI_Wait*/MPI_Test*
  desbal    maior tempo de cálculo / tempo médio de cálculo (1,00 = ideal)
  infl      tempo médio de cálculo de um rank x P / tempo do seq: 1,00 quando
            cada núcleo calcula tão rápido quanto o seq sozinho; acima disso,
            os núcleos disputam a banda de memória (ou o cache ajuda, abaixo)
  KB/passo  bytes enviados por rank a cada passo (média)

--ranks mostra cada rank de uma configuração: onde o tempo de cálculo e o
de MPI se concentram (ex.: ranks no centro da malha mais lentos).
"""
import argparse
import csv
import statistics as st
from collections import defaultdict


def le(arquivos):
    tempos, perfis = [], []
    for nome in arquivos:
        with open(nome, newline="") as f:
            leitor = csv.DictReader(f)
            campos = leitor.fieldnames or []
            if "rank" in campos:
                perfis.extend(leitor)
            elif "tempo_s" in campos:
                tempos.extend(leitor)
    return tempos, perfis


def chave_config(r):
    return (r["versao"], int(r["N"]), int(r["nos"]), int(r["np"]))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("arquivos", nargs="+")
    ap.add_argument("--ranks", nargs=4, metavar=("VERSAO", "N", "P", "NOS"))
    args = ap.parse_args()
    tempos, perfis = le(args.arquivos)

    seq = defaultdict(list)
    for r in tempos:
        if r["versao"] == "seq":
            seq[int(r["N"])].append(float(r["tempo_s"]))
    seq = {n: st.mean(v) for n, v in seq.items()}

    # Agrupa as linhas de perfil por execução (job + rep + configuração)
    execucoes = defaultdict(list)
    for r in perfis:
        execucoes[(r["job"], r["rep"], r["bind"]) + chave_config(r)].append(r)

    if args.ranks:
        detalhe(execucoes, args.ranks)
        return

    por_config = defaultdict(list)
    for (job, rep, bind, *cfg), ranks in execucoes.items():
        passos = int(ranks[0]["passos"])
        t = max(float(r["janela_s"]) for r in ranks)
        calc = [float(r["calc_s"]) for r in ranks]
        mpi = [float(r["mpi_s"]) for r in ranks]
        espera = [float(r["t_espera_s"]) for r in ranks]
        nbytes = [float(r["bytes"]) for r in ranks]
        media_calc = st.mean(calc)
        por_config[tuple(cfg)].append({
            "tempo": t,
            "mpi": 100 * st.mean(mpi) / t if t else 0.0,
            "espera": 100 * st.mean(espera) / t if t else 0.0,
            "desbal": max(calc) / media_calc if media_calc else 1.0,
            "calc": media_calc,
            "kb": st.mean(nbytes) / passos / 1024,
        })

    cab = f"{'versao':8} {'N':>5} {'nós':>3} {'P':>3} {'reps':>4} {'tempo (s)':>15} {'speedup':>7} {'efic':>5} " \
          f"{'%mpi':>6} {'%espera':>7} {'desbal':>6} {'infl':>5} {'KB/passo':>8}"
    print(cab)
    print("-" * len(cab))
    anterior = None
    for cfg in sorted(por_config):
        versao, n, nos, p = cfg
        if anterior and anterior[:2] != (versao, n):
            print()
        anterior = cfg
        medidas = por_config[cfg]
        ts = [m["tempo"] for m in medidas]
        t = st.mean(ts)
        dp = st.stdev(ts) if len(ts) > 1 else 0.0
        media = lambda k: st.mean(m[k] for m in medidas)
        if n in seq:
            sp = seq[n] / t
            sp_txt, ef_txt = f"{sp:7.2f}", f"{sp / p:5.2f}"
            infl_txt = f"{media('calc') * p / seq[n]:5.2f}"
        else:
            sp_txt, ef_txt, infl_txt = f"{'-':>7}", f"{'-':>5}", f"{'-':>5}"
        print(f"{versao:8} {n:5d} {nos:3d} {p:3d} {len(ts):4d} {t:8.3f} ±{dp:6.3f} {sp_txt} {ef_txt} "
              f"{media('mpi'):6.1f} {media('espera'):7.1f} {media('desbal'):6.2f} {infl_txt} {media('kb'):8.1f}")

    sem_perfil = sorted({chave_config(r) for r in tempos if r["versao"] != "seq"} - set(por_config))
    if seq:
        print("\nseq: " + ", ".join(f"N={n}: {t:.2f} s" for n, t in sorted(seq.items())))
    if sem_perfil:
        print(f"\n({len(sem_perfil)} configurações têm tempo mas não têm perfil; rode com PERFIL=1)")


def detalhe(execucoes, alvo):
    versao, n, p, nos = alvo[0], int(alvo[1]), int(alvo[2]), int(alvo[3])
    por_rank = defaultdict(list)
    for (job, rep, bind, v, nn, no, pp), ranks in execucoes.items():
        if (v, nn, pp, no) == (versao, n, p, nos):
            for r in ranks:
                por_rank[int(r["rank"])].append(r)
    if not por_rank:
        raise SystemExit(f"Nenhuma execução de {versao} com N={n}, P={p} em {nos} nó(s)")
    media = lambda rs, k: st.mean(float(r[k]) for r in rs)
    print(f"{versao} N={n} P={p} em {nos} nó(s): médias de {len(por_rank[0])} repetição(ões)\n")
    print(f"{'rank':>4} {'host':10} {'calc (s)':>9} {'mpi (s)':>8} {'espera (s)':>10} {'envios':>7}")
    for rank in sorted(por_rank):
        rs = por_rank[rank]
        print(f"{rank:4d} {rs[0]['host'][:10]:10} {media(rs, 'calc_s'):9.3f} {media(rs, 'mpi_s'):8.3f} "
              f"{media(rs, 't_espera_s'):10.3f} {media(rs, 'msgs'):7.0f}")


if __name__ == "__main__":
    main()
