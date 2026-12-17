#!/usr/bin/env python3
"""Compara duas malhas finais gravadas pelas simulações (argumento arquivo_malha).

Uso: python3 scripts/compara_malhas.py referencia.bin outra.bin [tolerancia]

Os arquivos têm N*N doubles nativos em ordem por linhas. Sai com código 0 se
as malhas forem idênticas bit a bit ou se a maior diferença relativa ficar
dentro da tolerância (padrão 1e-12); sai com 1 caso contrário.

Feito para malhas de validação (N até alguns milhares): o laço é Python puro.
"""
import math
import sys
from array import array


def ler(caminho):
    dados = array("d")
    with open(caminho, "rb") as f:
        dados.frombytes(f.read())
    return dados


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    tolerancia = float(sys.argv[3]) if len(sys.argv) == 4 else 1e-12

    a, b = ler(sys.argv[1]), ler(sys.argv[2])
    if len(a) != len(b):
        sys.exit(f"Tamanhos diferentes: {len(a)} e {len(b)} valores")
    n = math.isqrt(len(a))
    if n * n != len(a):
        sys.exit(f"{len(a)} valores não formam uma malha quadrada")

    if a.tobytes() == b.tobytes():
        print(f"N = {n}: idênticas bit a bit")
        return

    escala = max(abs(x) for x in a) or 1.0
    diferentes, maior, onde = 0, 0.0, 0
    for k, (x, y) in enumerate(zip(a, b)):
        if x != y:
            diferentes += 1
            d = abs(x - y)
            if d > maior:
                maior, onde = d, k
    relativa = maior / escala
    print(f"N = {n}: {diferentes} células diferentes; maior diferença {maior:.3e} "
          f"em ({onde // n}, {onde % n}), relativa ao máximo |u| {relativa:.3e}")
    sys.exit(0 if relativa <= tolerancia else 1)


if __name__ == "__main__":
    main()
