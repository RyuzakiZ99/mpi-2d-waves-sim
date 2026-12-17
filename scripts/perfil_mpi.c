/*
 * perfil_mpi: mede quanto tempo cada processo passa dentro de funções MPI
 * durante o laço de tempo, sem alterar o programa medido.
 *
 * Usa a interface de profiling do MPI (PMPI): esta biblioteca define
 * MPI_Isend, MPI_Waitall etc., mede o tempo de cada chamada e repassa para a
 * implementação real (PMPI_Isend, PMPI_Waitall...). Carregada com LD_PRELOAD,
 * vale para qualquer versão, da IA ou otimizada:
 *
 *   make perfil
 *   mpirun -x LD_PRELOAD=$PWD/exe/libperfil_mpi.so -x PERFIL_SAIDA=perfil.csv \
 *          -np 4 ./exe/mpi_ia 4096 1000
 *
 * Use sempre -x LD_PRELOAD=...; não exporte LD_PRELOAD no shell: o próprio
 * mpirun carregaria a biblioteca e falharia.
 *
 * Região medida ("janela"): começa na saída de um MPI_Barrier e termina na
 * entrada da operação coletiva global seguinte (MPI_Reduce, MPI_Allreduce,
 * MPI_Gather...), ou no MPI_Finalize. Barreiras dentro da janela contam como
 * tempo de MPI. Se houver várias janelas, vale a mais longa, que é o laço de
 * tempo: o contrato das versões exige um MPI_Barrier logo antes dele, e o
 * tempo é reduzido logo depois. Para conferir, a maior janela entre os ranks
 * deve bater com o tempo_s que o programa imprime.
 *
 * Saída: no MPI_Finalize, o rank 0 acrescenta ao arquivo PERFIL_SAIDA (ou
 * imprime no stderr, se a variável não existir) uma linha por rank. As
 * variáveis PERFIL_CABECALHO e PERFIL_ROTULO, se existirem, acrescentam
 * colunas de identificação no início de cada linha (ex.: versao,N,np).
 *
 * Funções medidas: envio e recepção ponto a ponto (bloqueantes, não
 * bloqueantes e persistentes), esperas e testes, Sendrecv, coletivas de
 * vizinhança e barreira. Comunicação unilateral (MPI_Put, MPI_Get,
 * MPI_Win_*) não é medida: se uma versão usar, o tempo dela cai em calc_s.
 */

#include <mpi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ENVIO, RECEPCAO, ESPERA, TROCA, PERSISTENTE, VIZINHANCA, BARREIRA, NCAT };
static const char *NOME_CAT[NCAT] = {
    "envio", "recepcao", "espera", "troca", "persistente", "vizinhanca", "barreira"
};

typedef struct {
    double janela;          // duração da janela (s)
    double tempo[NCAT];     // tempo dentro de cada categoria de função (s)
    double chamadas[NCAT];  // número de chamadas (double, para ir num MPI_DOUBLE)
    double msgs;            // mensagens enviadas
    double bytes;           // bytes enviados
} Contagem;

#define NCAMPOS (sizeof(Contagem) / sizeof(double))

static Contagem atual, melhor;
static int dentro = 0;      // estamos numa janela?
static double inicio_janela;

static void abre_janela(void) {
    memset(&atual, 0, sizeof atual);
    dentro = 1;
    inicio_janela = PMPI_Wtime();
}

static void fecha_janela(void) {
    if (!dentro) return;
    atual.janela = PMPI_Wtime() - inicio_janela;
    dentro = 0;
    if (atual.janela > melhor.janela) melhor = atual;
}

static void conta_envio(int count, MPI_Datatype tipo) {
    if (!dentro) return;
    int tam = 0;
    PMPI_Type_size(tipo, &tam);
    atual.msgs += 1;
    atual.bytes += (double)count * tam;
}

// Mede a chamada se estivermos numa janela; fora dela, só repassa.
#define MEDE(cat, chamada)                              \
    do {                                                \
        if (!dentro) return chamada;                    \
        double t0_ = PMPI_Wtime();                      \
        int r_ = chamada;                               \
        atual.tempo[cat] += PMPI_Wtime() - t0_;         \
        atual.chamadas[cat] += 1;                       \
        return r_;                                      \
    } while (0)

/* ---- Ponto a ponto ------------------------------------------------------ */

int MPI_Send(const void *b, int c, MPI_Datatype t, int d, int tag, MPI_Comm cm) {
    conta_envio(c, t); MEDE(ENVIO, PMPI_Send(b, c, t, d, tag, cm));
}
int MPI_Ssend(const void *b, int c, MPI_Datatype t, int d, int tag, MPI_Comm cm) {
    conta_envio(c, t); MEDE(ENVIO, PMPI_Ssend(b, c, t, d, tag, cm));
}
int MPI_Rsend(const void *b, int c, MPI_Datatype t, int d, int tag, MPI_Comm cm) {
    conta_envio(c, t); MEDE(ENVIO, PMPI_Rsend(b, c, t, d, tag, cm));
}
int MPI_Bsend(const void *b, int c, MPI_Datatype t, int d, int tag, MPI_Comm cm) {
    conta_envio(c, t); MEDE(ENVIO, PMPI_Bsend(b, c, t, d, tag, cm));
}
int MPI_Isend(const void *b, int c, MPI_Datatype t, int d, int tag, MPI_Comm cm, MPI_Request *r) {
    conta_envio(c, t); MEDE(ENVIO, PMPI_Isend(b, c, t, d, tag, cm, r));
}
int MPI_Issend(const void *b, int c, MPI_Datatype t, int d, int tag, MPI_Comm cm, MPI_Request *r) {
    conta_envio(c, t); MEDE(ENVIO, PMPI_Issend(b, c, t, d, tag, cm, r));
}
int MPI_Irsend(const void *b, int c, MPI_Datatype t, int d, int tag, MPI_Comm cm, MPI_Request *r) {
    conta_envio(c, t); MEDE(ENVIO, PMPI_Irsend(b, c, t, d, tag, cm, r));
}
int MPI_Ibsend(const void *b, int c, MPI_Datatype t, int d, int tag, MPI_Comm cm, MPI_Request *r) {
    conta_envio(c, t); MEDE(ENVIO, PMPI_Ibsend(b, c, t, d, tag, cm, r));
}
int MPI_Recv(void *b, int c, MPI_Datatype t, int s, int tag, MPI_Comm cm, MPI_Status *st) {
    MEDE(RECEPCAO, PMPI_Recv(b, c, t, s, tag, cm, st));
}
int MPI_Irecv(void *b, int c, MPI_Datatype t, int s, int tag, MPI_Comm cm, MPI_Request *r) {
    MEDE(RECEPCAO, PMPI_Irecv(b, c, t, s, tag, cm, r));
}
int MPI_Sendrecv(const void *sb, int sc, MPI_Datatype st_, int d, int stag,
                 void *rb, int rc, MPI_Datatype rt, int s, int rtag, MPI_Comm cm, MPI_Status *st) {
    conta_envio(sc, st_);
    MEDE(TROCA, PMPI_Sendrecv(sb, sc, st_, d, stag, rb, rc, rt, s, rtag, cm, st));
}
int MPI_Sendrecv_replace(void *b, int c, MPI_Datatype t, int d, int stag, int s, int rtag,
                         MPI_Comm cm, MPI_Status *st) {
    conta_envio(c, t);
    MEDE(TROCA, PMPI_Sendrecv_replace(b, c, t, d, stag, s, rtag, cm, st));
}

/* ---- Persistentes: só tempo e chamadas; msgs e bytes não são contados -- */

int MPI_Start(MPI_Request *r) {
    MEDE(PERSISTENTE, PMPI_Start(r));
}
int MPI_Startall(int n, MPI_Request r[]) {
    MEDE(PERSISTENTE, PMPI_Startall(n, r));
}

/* ---- Esperas e testes --------------------------------------------------- */

int MPI_Wait(MPI_Request *r, MPI_Status *st) {
    MEDE(ESPERA, PMPI_Wait(r, st));
}
int MPI_Waitall(int n, MPI_Request r[], MPI_Status st[]) {
    MEDE(ESPERA, PMPI_Waitall(n, r, st));
}
int MPI_Waitany(int n, MPI_Request r[], int *i, MPI_Status *st) {
    MEDE(ESPERA, PMPI_Waitany(n, r, i, st));
}
int MPI_Waitsome(int n, MPI_Request r[], int *out, int idx[], MPI_Status st[]) {
    MEDE(ESPERA, PMPI_Waitsome(n, r, out, idx, st));
}
int MPI_Test(MPI_Request *r, int *f, MPI_Status *st) {
    MEDE(ESPERA, PMPI_Test(r, f, st));
}
int MPI_Testall(int n, MPI_Request r[], int *f, MPI_Status st[]) {
    MEDE(ESPERA, PMPI_Testall(n, r, f, st));
}
int MPI_Testany(int n, MPI_Request r[], int *i, int *f, MPI_Status *st) {
    MEDE(ESPERA, PMPI_Testany(n, r, i, f, st));
}
int MPI_Testsome(int n, MPI_Request r[], int *out, int idx[], MPI_Status st[]) {
    MEDE(ESPERA, PMPI_Testsome(n, r, out, idx, st));
}

/* ---- Coletivas de vizinhança (topologias cartesianas e de grafo) -------- */

int MPI_Neighbor_alltoall(const void *sb, int sc, MPI_Datatype st_, void *rb, int rc,
                          MPI_Datatype rt, MPI_Comm cm) {
    MEDE(VIZINHANCA, PMPI_Neighbor_alltoall(sb, sc, st_, rb, rc, rt, cm));
}
int MPI_Neighbor_alltoallv(const void *sb, const int sc[], const int sd[], MPI_Datatype st_,
                           void *rb, const int rc[], const int rd[], MPI_Datatype rt, MPI_Comm cm) {
    MEDE(VIZINHANCA, PMPI_Neighbor_alltoallv(sb, sc, sd, st_, rb, rc, rd, rt, cm));
}
int MPI_Neighbor_alltoallw(const void *sb, const int sc[], const MPI_Aint sd[], const MPI_Datatype st_[],
                           void *rb, const int rc[], const MPI_Aint rd[], const MPI_Datatype rt[],
                           MPI_Comm cm) {
    MEDE(VIZINHANCA, PMPI_Neighbor_alltoallw(sb, sc, sd, st_, rb, rc, rd, rt, cm));
}
int MPI_Neighbor_allgather(const void *sb, int sc, MPI_Datatype st_, void *rb, int rc,
                           MPI_Datatype rt, MPI_Comm cm) {
    MEDE(VIZINHANCA, PMPI_Neighbor_allgather(sb, sc, st_, rb, rc, rt, cm));
}
int MPI_Ineighbor_alltoall(const void *sb, int sc, MPI_Datatype st_, void *rb, int rc,
                           MPI_Datatype rt, MPI_Comm cm, MPI_Request *r) {
    MEDE(VIZINHANCA, PMPI_Ineighbor_alltoall(sb, sc, st_, rb, rc, rt, cm, r));
}
int MPI_Ineighbor_alltoallv(const void *sb, const int sc[], const int sd[], MPI_Datatype st_,
                            void *rb, const int rc[], const int rd[], MPI_Datatype rt,
                            MPI_Comm cm, MPI_Request *r) {
    MEDE(VIZINHANCA, PMPI_Ineighbor_alltoallv(sb, sc, sd, st_, rb, rc, rd, rt, cm, r));
}
int MPI_Ineighbor_alltoallw(const void *sb, const int sc[], const MPI_Aint sd[], const MPI_Datatype st_[],
                            void *rb, const int rc[], const MPI_Aint rd[], const MPI_Datatype rt[],
                            MPI_Comm cm, MPI_Request *r) {
    MEDE(VIZINHANCA, PMPI_Ineighbor_alltoallw(sb, sc, sd, st_, rb, rc, rd, rt, cm, r));
}

/* ---- Barreira: abre a janela, ou conta como tempo de MPI dentro dela ---- */

int MPI_Barrier(MPI_Comm cm) {
    if (dentro) MEDE(BARREIRA, PMPI_Barrier(cm));
    int r = PMPI_Barrier(cm);
    abre_janela();
    return r;
}

/* ---- Coletivas globais: fecham a janela --------------------------------- */

int MPI_Reduce(const void *sb, void *rb, int c, MPI_Datatype t, MPI_Op op, int raiz, MPI_Comm cm) {
    fecha_janela(); return PMPI_Reduce(sb, rb, c, t, op, raiz, cm);
}
int MPI_Allreduce(const void *sb, void *rb, int c, MPI_Datatype t, MPI_Op op, MPI_Comm cm) {
    fecha_janela(); return PMPI_Allreduce(sb, rb, c, t, op, cm);
}
int MPI_Gather(const void *sb, int sc, MPI_Datatype st_, void *rb, int rc, MPI_Datatype rt,
               int raiz, MPI_Comm cm) {
    fecha_janela(); return PMPI_Gather(sb, sc, st_, rb, rc, rt, raiz, cm);
}
int MPI_Gatherv(const void *sb, int sc, MPI_Datatype st_, void *rb, const int rc[], const int d[],
                MPI_Datatype rt, int raiz, MPI_Comm cm) {
    fecha_janela(); return PMPI_Gatherv(sb, sc, st_, rb, rc, d, rt, raiz, cm);
}
int MPI_Allgather(const void *sb, int sc, MPI_Datatype st_, void *rb, int rc, MPI_Datatype rt,
                  MPI_Comm cm) {
    fecha_janela(); return PMPI_Allgather(sb, sc, st_, rb, rc, rt, cm);
}
int MPI_Allgatherv(const void *sb, int sc, MPI_Datatype st_, void *rb, const int rc[], const int d[],
                   MPI_Datatype rt, MPI_Comm cm) {
    fecha_janela(); return PMPI_Allgatherv(sb, sc, st_, rb, rc, d, rt, cm);
}
int MPI_Bcast(void *b, int c, MPI_Datatype t, int raiz, MPI_Comm cm) {
    fecha_janela(); return PMPI_Bcast(b, c, t, raiz, cm);
}
int MPI_Scatter(const void *sb, int sc, MPI_Datatype st_, void *rb, int rc, MPI_Datatype rt,
                int raiz, MPI_Comm cm) {
    fecha_janela(); return PMPI_Scatter(sb, sc, st_, rb, rc, rt, raiz, cm);
}
int MPI_Scatterv(const void *sb, const int sc[], const int d[], MPI_Datatype st_, void *rb, int rc,
                 MPI_Datatype rt, int raiz, MPI_Comm cm) {
    fecha_janela(); return PMPI_Scatterv(sb, sc, d, st_, rb, rc, rt, raiz, cm);
}
int MPI_Alltoall(const void *sb, int sc, MPI_Datatype st_, void *rb, int rc, MPI_Datatype rt,
                 MPI_Comm cm) {
    fecha_janela(); return PMPI_Alltoall(sb, sc, st_, rb, rc, rt, cm);
}

/* ---- Relatório ---------------------------------------------------------- */

int MPI_Finalize(void) {
    fecha_janela();

    int rank, size;
    PMPI_Comm_rank(MPI_COMM_WORLD, &rank);
    PMPI_Comm_size(MPI_COMM_WORLD, &size);

    char host[MPI_MAX_PROCESSOR_NAME] = {0};
    int tam;
    PMPI_Get_processor_name(host, &tam);

    Contagem *todos = NULL;
    char *hosts = NULL;
    if (rank == 0) {
        todos = malloc((size_t)size * sizeof(Contagem));
        hosts = malloc((size_t)size * MPI_MAX_PROCESSOR_NAME);
    }
    PMPI_Gather(&melhor, NCAMPOS, MPI_DOUBLE, todos, NCAMPOS, MPI_DOUBLE, 0, MPI_COMM_WORLD);
    PMPI_Gather(host, MPI_MAX_PROCESSOR_NAME, MPI_CHAR, hosts, MPI_MAX_PROCESSOR_NAME, MPI_CHAR,
                0, MPI_COMM_WORLD);

    if (rank == 0 && todos && hosts) {
        const char *caminho = getenv("PERFIL_SAIDA");
        const char *cab = getenv("PERFIL_CABECALHO");
        const char *rot = getenv("PERFIL_ROTULO");
        FILE *f = caminho ? fopen(caminho, "a") : stderr;
        if (!f) {
            fprintf(stderr, "perfil_mpi: não consegui abrir '%s'\n", caminho);
            f = stderr;
        }
        fseek(f, 0, SEEK_END);
        if (f == stderr || ftell(f) == 0) {
            if (cab) fprintf(f, "%s,", cab);
            fprintf(f, "rank,host,janela_s,mpi_s,calc_s");
            for (int c = 0; c < NCAT; c++) fprintf(f, ",t_%s_s", NOME_CAT[c]);
            for (int c = 0; c < NCAT; c++) fprintf(f, ",n_%s", NOME_CAT[c]);
            fprintf(f, ",msgs,bytes\n");
        }
        for (int r = 0; r < size; r++) {
            const Contagem *k = &todos[r];
            double mpi = 0.0;
            for (int c = 0; c < NCAT; c++) mpi += k->tempo[c];
            if (rot) fprintf(f, "%s,", rot);
            fprintf(f, "%d,%s,%.6f,%.6f,%.6f", r, hosts + (size_t)r * MPI_MAX_PROCESSOR_NAME,
                    k->janela, mpi, k->janela - mpi);
            for (int c = 0; c < NCAT; c++) fprintf(f, ",%.6f", k->tempo[c]);
            for (int c = 0; c < NCAT; c++) fprintf(f, ",%.0f", k->chamadas[c]);
            fprintf(f, ",%.0f,%.0f\n", k->msgs, k->bytes);
        }
        if (f != stderr) fclose(f);
    }
    free(todos);
    free(hosts);
    return PMPI_Finalize();
}
