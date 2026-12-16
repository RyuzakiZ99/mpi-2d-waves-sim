#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <unistd.h>
#include <mpi.h>

#define N 40                // Tamanho da malha global (N x N)
#define PASSOS 300          // Número de iterações no tempo
#define AMORTECIMENTO 0.995 // Fator de dissipação de energia

int main(int argc, char** argv) {
    int rank, size;

    MPI_Init(&argc, &argv);
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    // 1. Decomposição de Domínio 1D (divisão por linhas)
    // Suporta qualquer valor de N, mesmo que não seja divisível por 'size'
    int base_rows = N / size;
    int remainder = N % size;
    int local_N = base_rows + (rank < remainder ? 1 : 0);

    // Linha global inicial deste processo
    int start_row = rank * base_rows + (rank < remainder ? rank : remainder);

    // Alocação contígua com 2 linhas extras (ghost cells: topo=0, base=local_N+1)
    int rows_with_ghosts = local_N + 2;
    double (*u_prox)[N] = calloc(rows_with_ghosts, sizeof(*u_prox));
    double (*u)[N]      = calloc(rows_with_ghosts, sizeof(*u));
    double (*u_ant)[N]  = calloc(rows_with_ghosts, sizeof(*u_ant));

    // Parâmetros de estabilidade (Número de Courant)
    double C = 0.5;
    double C2 = C * C;

    // 2. Condição inicial: perturbação no centro global da malha
    int centro = N / 2;
    if (centro >= start_row && centro < start_row + local_N) {
        int local_centro = (centro - start_row) + 1; // +1 devido à ghost cell superior
        u[local_centro][centro] = 10.0;
        u_ant[local_centro][centro] = 10.0;
    }

    // Estruturas auxiliares no rank 0 para reunir a malha e renderizar
    double (*global_u)[N] = NULL;
    int *recvcounts = NULL;
    int *displs = NULL;

    if (rank == 0) {
        global_u = malloc(N * N * sizeof(double));
        recvcounts = malloc(size * sizeof(int));
        displs = malloc(size * sizeof(int));

        int offset = 0;
        for (int p = 0; p < size; p++) {
            int p_rows = base_rows + (p < remainder ? 1 : 0);
            recvcounts[p] = p_rows * N;
            displs[p] = offset;
            offset += recvcounts[p];
        }
        printf("\033[2J"); // Limpa o terminal
    }

    // Define os vizinhos superior e inferior (MPI_PROC_NULL ignora comunicação nas bordas globais)
    int up_neighbor   = (rank > 0) ? rank - 1 : MPI_PROC_NULL;
    int down_neighbor = (rank < size - 1) ? rank + 1 : MPI_PROC_NULL;

    // 3. Loop principal de simulação
    for (int t = 0; t < PASSOS; t++) {
        // Troca de fronteiras (Halo Exchange) usando MPI_Sendrecv para evitar deadlocks
        // Envia primeira linha real (1) para cima e recebe na ghost cell inferior (local_N + 1)
        MPI_Sendrecv(u[1], N, MPI_DOUBLE, up_neighbor, 0,
                     u[local_N + 1], N, MPI_DOUBLE, down_neighbor, 0,
                     MPI_COMM_WORLD, MPI_STATUS_IGNORE);

        // Envia última linha real (local_N) para baixo e recebe na ghost cell superior (0)
        MPI_Sendrecv(u[local_N], N, MPI_DOUBLE, down_neighbor, 1,
                     u[0], N, MPI_DOUBLE, up_neighbor, 1,
                     MPI_COMM_WORLD, MPI_STATUS_IGNORE);

        // Define limites locais para manter as bordas globais (linha 0 e linha N-1) fixas em 0
        int i_start = (rank == 0) ? 2 : 1;
        int i_end   = (rank == size - 1) ? local_N - 1 : local_N;

        // Cálculo do próximo passo no tempo
        for (int i = i_start; i <= i_end; i++) {
            for (int j = 1; j < N - 1; j++) {
                double laplaciano = u[i+1][j] + u[i-1][j] + u[i][j+1] + u[i][j-1] - 4.0 * u[i][j];
                u_prox[i][j] = (2.0 * u[i][j] - u_ant[i][j] + C2 * laplaciano) * AMORTECIMENTO;
            }
        }

        // Renderiza no terminal a cada 2 passos (apenas no rank 0)
        if (t % 2 == 0) {
            // Reúne apenas as linhas reais (a partir de u[1]) de cada processo
            MPI_Gatherv(u[1], local_N * N, MPI_DOUBLE,
                        global_u, recvcounts, displs, MPI_DOUBLE,
                        0, MPI_COMM_WORLD);

            if (rank == 0) {
                printf("\033[H");
                printf("Passo: %d/%d (Processos MPI: %d)\n", t, PASSOS, size);
                for (int i = 0; i < N; i++) {
                    for (int j = 0; j < N; j++) {
                        double val = global_u[i][j];
                        if (val > 0.5)        printf("@@");
                        else if (val > 0.1)   printf("++");
                        else if (val > 0.02)  printf("..");
                        else if (val < -0.5)  printf("##");
                        else if (val < -0.1)  printf("--");
                        else if (val < -0.02) printf("  ");
                        else                  printf("  ");
                    }
                    printf("\n");
                }
                usleep(40000);
            }
        }

        // Atualiza os estados locais (troca de ponteiros é mais rápida que cópia de matriz)
        double (*temp)[N] = u_ant;
        u_ant = u;
        u = u_prox;
        u_prox = temp;
    }

    // Liberação de memória
    free(u_prox);
    free(u);
    free(u_ant);
    if (rank == 0) {
        free(global_u);
        free(recvcounts);
        free(displs);
    }

    MPI_Finalize();
    return 0;
}