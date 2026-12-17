/*
 * Simulação da equação da onda 2D por diferenças finitas: versão paralela MPI.
 *
 * Estratégia:
 *   - Decomposição 1D por faixas horizontais (linhas contíguas em memória).
 *   - Comunicação assíncrona (MPI_Irecv/MPI_Isend) sobreposta ao cálculo do
 *     interior da faixa local para ocultar a latência (especialmente via TCP).
 *   - Uso de ponteiros __restrict__ e alocação alinhada para vetorização SIMD.
 *   - Suporte a qualquer N >= 3 e qualquer P >= 1 (inclusive N não divisível
 *     por P e P > N - 2).
 *
 * Uso:   mpirun -np P ./exe/mpi_ia [N] [PASSOS] [arquivo_malha]
 * Saída: mpi_ia,N,passos,P,tempo_s,soma,soma_abs (apenas rank 0)
 */

#include <limits.h>
#include <math.h>
#include <mpi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N_PADRAO      40
#define PASSOS_PADRAO 300
#define AMORTECIMENTO 0.995 // Fator de dissipação de energia (1.0 = sem perda)

static int ler_inteiro(const char *texto, const char *nome, long minimo, long maximo, int rank) {
    char *fim;
    long valor = strtol(texto, &fim, 10);
    if (*texto == '\0' || *fim != '\0' || valor < minimo || valor > maximo) {
        if (rank == 0) {
            fprintf(stderr, "%s inválido: '%s' (aceito de %ld a %ld)\n", nome, texto, minimo, maximo);
        }
        MPI_Abort(MPI_COMM_WORLD, EXIT_FAILURE);
    }
    return (int)valor;
}

static double *alocar_alinhado_zerado(size_t count) {
    if (count == 0) {
        return NULL;
    }
    void *ptr = NULL;
    size_t bytes = count * sizeof(double);
    if (posix_memalign(&ptr, 64, bytes) != 0 || ptr == NULL) {
        return NULL;
    }
    memset(ptr, 0, bytes);
    return (double *)ptr;
}

static inline void atualizar_linha(
    int i,
    int n,
    double C2,
    const double * __restrict__ u_ant,
    const double * __restrict__ u,
    double * __restrict__ u_prox
) {
    const size_t row     = (size_t)i * (size_t)n;
    const size_t row_up  = row - (size_t)n;
    const size_t row_dn  = row + (size_t)n;

    const double * __restrict__ p_u    = u + row;
    const double * __restrict__ p_up   = u + row_up;
    const double * __restrict__ p_dn   = u + row_dn;
    const double * __restrict__ p_ant  = u_ant + row;
    double * __restrict__       p_prox = u_prox + row;

    for (int j = 1; j < n - 1; j++) {
        double laplaciano = p_dn[j] + p_up[j] + p_u[j + 1] + p_u[j - 1] - 4.0 * p_u[j];
        p_prox[j] = (2.0 * p_u[j] - p_ant[j] + C2 * laplaciano) * AMORTECIMENTO;
    }
}

int main(int argc, char **argv) {
    MPI_Init(&argc, &argv);

    int rank = 0, size = 1;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    if (argc > 4) {
        if (rank == 0) {
            fprintf(stderr, "Uso: %s [N] [PASSOS] [arquivo_malha]\n", argv[0]);
        }
        MPI_Finalize();
        return EXIT_FAILURE;
    }

    int n      = argc > 1 ? ler_inteiro(argv[1], "N", 3, 100000, rank) : N_PADRAO;
    int passos = argc > 2 ? ler_inteiro(argv[2], "PASSOS", 1, INT_MAX, rank) : PASSOS_PADRAO;
    const char *arquivo_malha = argc > 3 ? argv[3] : NULL;

    // Distribuição balanceada das (n - 2) linhas internas globais: índices [1, n - 2]
    int total_internas = n - 2;
    int base = total_internas / size;
    int resto = total_internas % size;

    int local_rows = base + (rank < resto ? 1 : 0);
    int start_global = 1 + rank * base + (rank < resto ? rank : resto); // 1-based global row

    // Vizinhos ativos (que possuem ao menos 1 linha interna)
    int rank_ativo = (local_rows > 0);
    int up_rank   = MPI_PROC_NULL;
    int down_rank = MPI_PROC_NULL;
    if (rank_ativo) {
        if (rank > 0 && (base + ((rank - 1) < resto ? 1 : 0)) > 0) {
            up_rank = rank - 1;
        }
        if (rank < size - 1 && (base + ((rank + 1) < resto ? 1 : 0)) > 0) {
            down_rank = rank + 1;
        }
    }

    // Alocação das três malhas locais com 2 linhas fantasmas (halo superior e inferior):
    // índice local 0 -> halo superior (global start_global - 1)
    // índices locais [1 .. local_rows] -> linhas próprias
    // índice local local_rows + 1 -> halo inferior (global start_global + local_rows)
    int alloc_rows = rank_ativo ? (local_rows + 2) : 0;
    size_t local_elems = (size_t)alloc_rows * (size_t)n;

    double *u_prox = alocar_alinhado_zerado(local_elems);
    double *u      = alocar_alinhado_zerado(local_elems);
    double *u_ant  = alocar_alinhado_zerado(local_elems);

    if (rank_ativo && (!u_prox || !u || !u_ant)) {
        fprintf(stderr, "Rank %d: sem memória para N = %d\n", rank, n);
        MPI_Abort(MPI_COMM_WORLD, EXIT_FAILURE);
    }

    // Parâmetro de estabilidade (C = 0.5 -> C2 = 0.25)
    const double C = 0.5;
    const double C2 = C * C;

    // Condição inicial: pulso no centro da malha global (centro, centro)
    int centro = n / 2;
    if (rank_ativo && centro >= start_global && centro < start_global + local_rows) {
        int i_local = (centro - start_global) + 1;
        size_t idx = (size_t)i_local * (size_t)n + (size_t)centro;
        u[idx] = 10.0;
        u_ant[idx] = 10.0;
    }

    // Sincronização antes da medição de tempo do laço principal
    MPI_Barrier(MPI_COMM_WORLD);
    double t_inicio = MPI_Wtime();

    MPI_Request reqs[4];

    for (int t = 0; t < passos; t++) {
        if (rank_ativo) {
            int nreq = 0;

            // 1. Dispara trocas assíncronas de halo (se houver vizinhos)
            if (up_rank != MPI_PROC_NULL) {
                MPI_Irecv(u, n, MPI_DOUBLE, up_rank, 0, MPI_COMM_WORLD, &reqs[nreq++]);
                MPI_Isend(u + (size_t)n, n, MPI_DOUBLE, up_rank, 1, MPI_COMM_WORLD, &reqs[nreq++]);
            }
            if (down_rank != MPI_PROC_NULL) {
                MPI_Irecv(u + (size_t)(local_rows + 1) * (size_t)n, n, MPI_DOUBLE, down_rank, 1, MPI_COMM_WORLD, &reqs[nreq++]);
                MPI_Isend(u + (size_t)local_rows * (size_t)n, n, MPI_DOUBLE, down_rank, 0, MPI_COMM_WORLD, &reqs[nreq++]);
            }

            // 2. Atualiza as linhas do interior enquanto os halos trafegam
            for (int i = 2; i <= local_rows - 1; i++) {
                atualizar_linha(i, n, C2, u_ant, u, u_prox);
            }

            // 3. Aguarda a chegada dos halos
            if (nreq > 0) {
                MPI_Waitall(nreq, reqs, MPI_STATUSES_IGNORE);
            }

            // 4. Atualiza as linhas de fronteira da faixa local
            atualizar_linha(1, n, C2, u_ant, u, u_prox);
            if (local_rows > 1) {
                atualizar_linha(local_rows, n, C2, u_ant, u, u_prox);
            }

            // 5. Rotação dos ponteiros (avanço no tempo sem cópia)
            double *tmp = u_ant;
            u_ant  = u;
            u      = u_prox;
            u_prox = tmp;
        }
    }

    double tempo_local = MPI_Wtime() - t_inicio;
    double tempo_max = 0.0;
    MPI_Reduce(&tempo_local, &tempo_max, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);

    // Conferência fora da medição de tempo: soma e soma_abs globais
    double soma_local = 0.0, soma_abs_local = 0.0;
    if (rank_ativo) {
        for (int i = 1; i <= local_rows; i++) {
            const double *row = u + (size_t)i * (size_t)n;
            for (int j = 1; j < n - 1; j++) {
                double val = row[j];
                soma_local     += val;
                soma_abs_local += fabs(val);
            }
        }
    }

    double soma_global = 0.0, soma_abs_global = 0.0;
    MPI_Reduce(&soma_local, &soma_global, 1, MPI_DOUBLE, MPI_SUM, 0, MPI_COMM_WORLD);
    MPI_Reduce(&soma_abs_local, &soma_abs_global, 1, MPI_DOUBLE, MPI_SUM, 0, MPI_COMM_WORLD);

    // Gravação opcional da malha global inteira no formato binário do sequencial
    if (arquivo_malha) {
        double *global_buf = NULL;
        int *recvcounts = NULL;
        int *displs = NULL;

        if (rank == 0) {
            global_buf = alocar_alinhado_zerado((size_t)n * (size_t)n);
            recvcounts = malloc((size_t)size * sizeof(int));
            displs     = malloc((size_t)size * sizeof(int));
            if (!global_buf || !recvcounts || !displs) {
                fprintf(stderr, "Rank 0: sem memória para gravar a malha global N = %d\n", n);
                MPI_Abort(MPI_COMM_WORLD, EXIT_FAILURE);
            }

            int offset_rows = 1; // Linha 0 global fica zerada
            for (int r = 0; r < size; r++) {
                int r_rows = base + (r < resto ? 1 : 0);
                recvcounts[r] = r_rows * n;
                displs[r]     = offset_rows * n;
                offset_rows  += r_rows;
            }
        }

        const double *send_ptr = rank_ativo ? (u + (size_t)n) : NULL;
        int send_count = local_rows * n;

        MPI_Gatherv(
            send_ptr, send_count, MPI_DOUBLE,
            global_buf, recvcounts, displs, MPI_DOUBLE,
            0, MPI_COMM_WORLD
        );

        if (rank == 0) {
            FILE *f = fopen(arquivo_malha, "wb");
            size_t total = (size_t)n * (size_t)n;
            if (!f || fwrite(global_buf, sizeof(double), total, f) != total || fclose(f) != 0) {
                fprintf(stderr, "Erro ao gravar a malha em '%s'\n", arquivo_malha);
                free(global_buf);
                free(recvcounts);
                free(displs);
                MPI_Abort(MPI_COMM_WORLD, EXIT_FAILURE);
            }
            free(global_buf);
            free(recvcounts);
            free(displs);
        }
    }

    if (rank == 0) {
        printf("mpi_ia,%d,%d,%d,%.6f,%.17g,%.17g\n",
               n, passos, size, tempo_max, soma_global, soma_abs_global);
    }

    free(u_prox);
    free(u);
    free(u_ant);

    MPI_Finalize();
    return EXIT_SUCCESS;
}