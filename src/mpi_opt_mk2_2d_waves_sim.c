/*
 * Simulação da equação da onda 2D por diferenças finitas: versão paralela MPI e aprimorada
 * com 2 buffers e halo profundo (troca a cada K passos).
 *
 * Estratégia:
 *   - Decomposição 1D por faixas horizontais (linhas contíguas em memória).
 *   - Halo profundo de tamanho K: cada rank armazena K linhas fantasmas acima
 *     e K abaixo para ambos os buffers (u e u_ant), trocando-as apenas uma vez
 *     a cada K passos (empacotadas em uma única mensagem por vizinho).
 *   - Nos subpassos internos (s = 0 .. steps-1), cada rank recalcula as linhas
 *     de sobreposição necessárias de forma independente.
 *
 * Uso:   mpirun -np P ./exe/mpi_opt_mk2 [N] [PASSOS] [arquivo_malha] [K]
 * Saída: mpi_opt,N,passos,P,tempo_s,soma,soma_abs (apenas rank 0)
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
    double * __restrict__ u_ant,
    const double * __restrict__ u
) {
    const size_t row     = (size_t)i * (size_t)n;
    const size_t row_up  = row - (size_t)n;
    const size_t row_dn  = row + (size_t)n;

    const double * __restrict__ p_u   = u + row;
    const double * __restrict__ p_up  = u + row_up;
    const double * __restrict__ p_dn  = u + row_dn;
    double * __restrict__       p_ant = u_ant + row;

    for (int j = 1; j < n - 1; j++) {
        double laplaciano = p_dn[j] + p_up[j] + p_u[j + 1] + p_u[j - 1] - 4.0 * p_u[j];
        p_ant[j] = (2.0 * p_u[j] - p_ant[j] + C2 * laplaciano) * AMORTECIMENTO;
    }
}

int main(int argc, char **argv) {
    MPI_Init(&argc, &argv);

    int rank = 0, size = 1;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    if (argc > 5) {
        if (rank == 0) {
            fprintf(stderr, "Uso: %s [N] [PASSOS] [arquivo_malha] [K]\n", argv[0]);
        }
        MPI_Finalize();
        return EXIT_FAILURE;
    }

    int n      = argc > 1 ? ler_inteiro(argv[1], "N", 3, 100000, rank) : N_PADRAO;
    int passos = argc > 2 ? ler_inteiro(argv[2], "PASSOS", 1, INT_MAX, rank) : PASSOS_PADRAO;
    const char *arquivo_malha = (argc > 3 && argv[3][0] != '\0') ? argv[3] : NULL;

    // Distribuição balanceada das (n - 2) linhas internas globais: índices [1, n - 2]
    int total_internas = n - 2;
    int base = total_internas / size;
    int resto = total_internas % size;

    int local_rows = base + (rank < resto ? 1 : 0);
    int start_global = 1 + rank * base + (rank < resto ? rank : resto); // 1-based global row

    // Menor número de linhas entre os ranks ativos (limita o K máximo seguro)
    int min_local_rows = (base > 0) ? base : 1;

    // Escolha de K (profundidade do halo):
    // Se não for informado via argv[4], escolhe um K conservador conforme N/P.
    int k_req = (argc > 4) ? ler_inteiro(argv[4], "K", 1, 64, rank) : 4;
    if (argc <= 4) {
        if (min_local_rows < 8) {
            k_req = 1;
        } else if (min_local_rows < 24) {
            k_req = 2;
        } else if (min_local_rows < 64) {
            k_req = 4;
        } else {
            k_req = 8;
        }
    }

    int k = k_req;
    if (k > min_local_rows) k = min_local_rows;
    if (k > passos)         k = passos;
    if (k < 1)              k = 1;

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

    // Alocação das duas malhas locais com K linhas fantasmas acima e K abaixo:
    // índices [0 .. k-1]                    -> halo superior
    // índices [k .. k + local_rows - 1]     -> linhas próprias
    // índices [k + local_rows .. local_rows + 2*k - 1] -> halo inferior
    int alloc_rows = rank_ativo ? (local_rows + 2 * k) : 0;
    size_t local_elems = (size_t)alloc_rows * (size_t)n;

    double *u     = alocar_alinhado_zerado(local_elems);
    double *u_ant = alocar_alinhado_zerado(local_elems);

    // Buffers contíguos para empacotar K linhas de u + K linhas de u_ant em 1 mensagem
    size_t halo_elems = (size_t)k * (size_t)n;
    size_t msg_elems  = 2 * halo_elems;
    double *send_up = NULL, *recv_up = NULL, *send_dn = NULL, *recv_dn = NULL;

    if (rank_ativo && up_rank != MPI_PROC_NULL) {
        send_up = alocar_alinhado_zerado(msg_elems);
        recv_up = alocar_alinhado_zerado(msg_elems);
    }
    if (rank_ativo && down_rank != MPI_PROC_NULL) {
        send_dn = alocar_alinhado_zerado(msg_elems);
        recv_dn = alocar_alinhado_zerado(msg_elems);
    }

    if (rank_ativo && (!u || !u_ant ||
        (up_rank != MPI_PROC_NULL && (!send_up || !recv_up)) ||
        (down_rank != MPI_PROC_NULL && (!send_dn || !recv_dn)))) {
        fprintf(stderr, "Rank %d: sem memória para N = %d, K = %d\n", rank, n, k);
        MPI_Abort(MPI_COMM_WORLD, EXIT_FAILURE);
    }

    // Parâmetro de estabilidade (C = 0.5 -> C2 = 0.25)
    const double C = 0.5;
    const double C2 = C * C;

    // Condição inicial: pulso no centro da malha global (centro, centro)
    int centro = n / 2;
    if (rank_ativo && centro >= start_global && centro < start_global + local_rows) {
        int i_local = (centro - start_global) + k;
        size_t idx = (size_t)i_local * (size_t)n + (size_t)centro;
        u[idx] = 10.0;
        u_ant[idx] = 10.0;
    }

    // Sincronização antes da medição de tempo do laço principal
    MPI_Barrier(MPI_COMM_WORLD);
    double t_inicio = MPI_Wtime();

    MPI_Request reqs[4];
    const size_t halo_bytes = halo_elems * sizeof(double);
    const size_t off_own_up = (size_t)k * (size_t)n;
    const size_t off_own_dn = (size_t)local_rows * (size_t)n;
    const size_t off_gh_dn  = (size_t)(k + local_rows) * (size_t)n;

    for (int t = 0; t < passos; t += k) {
        int steps = k;
        if (t + steps > passos) {
            steps = passos - t;
        }

        if (rank_ativo) {
            int nreq = 0;

            // 1. Empacota e dispara 1 troca assíncrona por vizinho a cada K passos
            if (up_rank != MPI_PROC_NULL) {
                memcpy(send_up,              u     + off_own_up, halo_bytes);
                memcpy(send_up + halo_elems, u_ant + off_own_up, halo_bytes);
                MPI_Irecv(recv_up, (int)msg_elems, MPI_DOUBLE, up_rank, 0, MPI_COMM_WORLD, &reqs[nreq++]);
                MPI_Isend(send_up, (int)msg_elems, MPI_DOUBLE, up_rank, 1, MPI_COMM_WORLD, &reqs[nreq++]);
            }
            if (down_rank != MPI_PROC_NULL) {
                memcpy(send_dn,              u     + off_own_dn, halo_bytes);
                memcpy(send_dn + halo_elems, u_ant + off_own_dn, halo_bytes);
                MPI_Irecv(recv_dn, (int)msg_elems, MPI_DOUBLE, down_rank, 1, MPI_COMM_WORLD, &reqs[nreq++]);
                MPI_Isend(send_dn, (int)msg_elems, MPI_DOUBLE, down_rank, 0, MPI_COMM_WORLD, &reqs[nreq++]);
            }

            if (nreq > 0) {
                MPI_Waitall(nreq, reqs, MPI_STATUSES_IGNORE);
            }

            // 2. Desempacota os halos profundos recebidos em u e u_ant
            if (up_rank != MPI_PROC_NULL) {
                memcpy(u,     recv_up,              halo_bytes);
                memcpy(u_ant, recv_up + halo_elems, halo_bytes);
            }
            if (down_rank != MPI_PROC_NULL) {
                memcpy(u     + off_gh_dn, recv_dn,              halo_bytes);
                memcpy(u_ant + off_gh_dn, recv_dn + halo_elems, halo_bytes);
            }

            // 3. Executa 'steps' passos seguidos sem comunicação.
            //    A cada subpasso s, a faixa válida encolhe 1 linha de cada lado com vizinho.
            for (int s = 0; s < steps; s++) {
                int i_start = (up_rank   != MPI_PROC_NULL) ? (s + 1) : k;
                int i_end   = (down_rank != MPI_PROC_NULL) ? (local_rows + 2 * k - 2 - s) : (k + local_rows - 1);

                for (int i = i_start; i <= i_end; i++) {
                    atualizar_linha(i, n, C2, u_ant, u);
                }

                // Troca dos ponteiros (u_ant agora guarda t+1 e passa a ser u)
                double *tmp = u;
                u     = u_ant;
                u_ant = tmp;
            }
        }
    }

    double tempo_local = MPI_Wtime() - t_inicio;
    double tempo_max = 0.0;
    MPI_Reduce(&tempo_local, &tempo_max, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);

    // Conferência fora da medição de tempo: soma e soma_abs globais (apenas linhas próprias)
    double soma_local = 0.0, soma_abs_local = 0.0;
    if (rank_ativo) {
        for (int i = k; i < k + local_rows; i++) {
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

        const double *send_ptr = rank_ativo ? (u + (size_t)k * (size_t)n) : NULL;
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
        printf("mpi_opt_mk2,%d,%d,%d,%.6f,%.17g,%.17g\n",
               n, passos, size, tempo_max, soma_global, soma_abs_global);
    }

    free(u);
    free(u_ant);
    free(send_up);
    free(recv_up);
    free(send_dn);
    free(recv_dn);

    MPI_Finalize();
    return EXIT_SUCCESS;
}