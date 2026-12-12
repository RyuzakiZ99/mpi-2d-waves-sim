
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <unistd.h>

#define N 40          // Tamanho da malha (N x N)
#define PASSOS 300    // Número de iterações no tempo
#define AMORTECIMENTO 0.995 // Fator de dissipação de energia (1.0 = sem perda)

int main() {
    // Três matrizes para guardar o estado: futuro (u_prox), atual (u) e passado (u_ant)
    double u_prox[N][N] = {0};
    double u[N][N]      = {0};
    double u_ant[N][N]  = {0};

    // Parâmetro de estabilidade (Número de Courant: C = c * dt / dx)
    // Para estabilidade em 2D, C deve ser <= 1 / sqrt(2) (~0.707)
    double C = 0.5;
    double C2 = C * C;

    // Condição inicial: uma perturbação (pulso) no centro da malha
    int centro = N / 2;
    u[centro][centro] = 10.0;
    u_ant[centro][centro] = 10.0;

    // Limpa o terminal antes de iniciar
    printf("\033[2J");

    for (int t = 0; t < PASSOS; t++) {
        // 1. Calcula o próximo passo no tempo (ignora as bordas para mantê-las fixas em 0)
        for (int i = 1; i < N - 1; i++) {
            for (int j = 1; j < N - 1; j++) {
                // Laplaciano discreto em 2D
                double laplaciano = u[i+1][j] + u[i-1][j] + u[i][j+1] + u[i][j-1] - 4.0 * u[i][j];
                
                // Equação de atualização da onda
                u_prox[i][j] = (2.0 * u[i][j] - u_ant[i][j] + C2 * laplaciano) * AMORTECIMENTO;
            }
        }

        // 2. Renderiza a malha no terminal a cada 2 passos
        if (t % 2 == 0) {
            printf("\033[H"); // Move o cursor para o topo esquerdo (evita piscar a tela)
            printf("Passo: %d/%d\n", t, PASSOS);
            for (int i = 0; i < N; i++) {
                for (int j = 0; j < N; j++) {
                    double val = u[i][j];
                    if (val > 0.5)       printf("@@"); // Crista alta
                    else if (val > 0.1)  printf("++"); // Crista média
                    else if (val > 0.02) printf(".."); // Crista baixa
                    else if (val < -0.5) printf("##"); // Vale fundo
                    else if (val < -0.1) printf("--"); // Vale médio
                    else if (val < -0.02)printf("  "); // Vale raso
                    else                 printf("  "); // Repouso
                }
                printf("\n");
            }
            usleep(40000); // Pausa de 40ms para animação fluida
        }

        // 3. Atualiza os estados para a próxima iteração
        for (int i = 0; i < N; i++) {
            for (int j = 0; j < N; j++) {
                u_ant[i][j] = u[i][j];
                u[i][j]     = u_prox[i][j];
            }
        }
    }

    return 0;
}