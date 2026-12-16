/*
 * Simulação da equação da onda 2D por diferenças finitas: versão sequencial.
 *
 * É a referência de desempenho e de corretude do trabalho. As versões MPI
 * seguem o mesmo contrato de entrada e saída:
 *
 *   Uso:   ./seq [N] [PASSOS] [arquivo_malha]
 *            N              tamanho da malha N x N (padrão 40, mínimo 3)
 *            PASSOS         iterações no tempo (padrão 300)
 *            arquivo_malha  opcional: grava a malha final em binário,
 *                           N*N doubles nativos, ordem por linhas
 *
 *   Saída: uma linha CSV no stdout, com as colunas
 *            versao,N,passos,np,tempo_s,soma,soma_abs
 *          tempo_s mede só o laço de tempo (sem alocação, sem verificação);
 *          soma e soma_abs são Σu e Σ|u| da malha final, para conferência
 *          rápida. A comparação exata entre versões usa arquivo_malha.
 *
 * Compilado com -DVISUAL, desenha a malha no terminal a cada 2 passos, como
 * a versão original. Nesse modo o tempo medido inclui as pausas e não vale
 * como medida de desempenho.
 */

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifdef VISUAL
#include <unistd.h>
#endif

#define N_PADRAO      40
#define PASSOS_PADRAO 300
#define AMORTECIMENTO 0.995 // Fator de dissipação de energia (1.0 = sem perda)

static double agora(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static int ler_inteiro(const char *texto, const char *nome, long minimo, long maximo) {
    char *fim;
    long valor = strtol(texto, &fim, 10);
    if (*texto == '\0' || *fim != '\0' || valor < minimo || valor > maximo) {
        fprintf(stderr, "%s inválido: '%s' (aceito de %ld a %ld)\n", nome, texto, minimo, maximo);
        exit(EXIT_FAILURE);
    }
    return (int)valor;
}

#ifdef VISUAL
static void desenha(int n, double u[n][n], int t, int passos) {
    printf("\033[H"); // Move o cursor para o topo esquerdo (evita piscar a tela)
    printf("Passo: %d/%d\n", t, passos);
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {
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
#endif

int main(int argc, char **argv) {
    if (argc > 4) {
        fprintf(stderr, "Uso: %s [N] [PASSOS] [arquivo_malha]\n", argv[0]);
        return EXIT_FAILURE;
    }
    int n      = argc > 1 ? ler_inteiro(argv[1], "N", 3, 100000) : N_PADRAO;
    int passos = argc > 2 ? ler_inteiro(argv[2], "PASSOS", 1, INT_MAX) : PASSOS_PADRAO;
    const char *arquivo_malha = argc > 3 ? argv[3] : NULL;

    // Três malhas no heap (a pilha não comporta N grande): futuro (u_prox),
    // atual (u) e passado (u_ant). calloc zera tudo, inclusive as bordas,
    // que nunca são escritas e por isso ficam fixas em 0.
    double (*u_prox)[n] = calloc(n, sizeof *u_prox);
    double (*u)[n]      = calloc(n, sizeof *u);
    double (*u_ant)[n]  = calloc(n, sizeof *u_ant);
    if (!u_prox || !u || !u_ant) {
        fprintf(stderr, "Sem memória para N = %d\n", n);
        return EXIT_FAILURE;
    }

    // Parâmetro de estabilidade (Número de Courant: C = c * dt / dx)
    // Para estabilidade em 2D, C deve ser <= 1 / sqrt(2) (~0.707)
    double C = 0.5;
    double C2 = C * C;

    // Condição inicial: uma perturbação (pulso) no centro da malha
    int centro = n / 2;
    u[centro][centro] = 10.0;
    u_ant[centro][centro] = 10.0;

#ifdef VISUAL
    printf("\033[2J"); // Limpa o terminal antes de iniciar
#endif

    double inicio = agora();

    for (int t = 0; t < passos; t++) {
        // 1. Calcula o próximo passo no tempo (ignora as bordas para mantê-las fixas em 0)
        for (int i = 1; i < n - 1; i++) {
            for (int j = 1; j < n - 1; j++) {
                // Laplaciano discreto em 2D
                double laplaciano = u[i+1][j] + u[i-1][j] + u[i][j+1] + u[i][j-1] - 4.0 * u[i][j];

                // Equação de atualização da onda
                u_prox[i][j] = (2.0 * u[i][j] - u_ant[i][j] + C2 * laplaciano) * AMORTECIMENTO;
            }
        }

#ifdef VISUAL
        // 2. Renderiza a malha no terminal a cada 2 passos
        if (t % 2 == 0) desenha(n, u, t, passos);
#endif

        // 3. Avança no tempo trocando os ponteiros, sem copiar as malhas.
        // O buffer que era u_ant vira o novo u_prox e é sobrescrito no
        // próximo passo; só o seu interior é escrito, e as bordas seguem 0.
        double (*tmp)[n] = u_ant;
        u_ant  = u;
        u      = u_prox;
        u_prox = tmp;
    }

    double tempo = agora() - inicio;

    // Conferência, fora da medição de tempo
    double soma = 0.0, soma_abs = 0.0;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {
            soma     += u[i][j];
            soma_abs += fabs(u[i][j]);
        }
    }

    if (arquivo_malha) {
        FILE *f = fopen(arquivo_malha, "wb");
        size_t total = (size_t)n * n;
        if (!f || fwrite(u, sizeof(double), total, f) != total || fclose(f) != 0) {
            fprintf(stderr, "Erro ao gravar a malha em '%s'\n", arquivo_malha);
            return EXIT_FAILURE;
        }
    }

    printf("seq,%d,%d,1,%.6f,%.17g,%.17g\n", n, passos, tempo, soma, soma_abs);

    free(u_prox);
    free(u);
    free(u_ant);
    return EXIT_SUCCESS;
}
