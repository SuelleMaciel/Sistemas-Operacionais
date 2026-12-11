// memory.c - gestao de memoria com paginacao, TLB e substituicao de paginas
//
// Organizacao:
//   - espaco virtual (128 MB): onde os blocos sao alocados com first-fit,
//     como na Atividade 06. Ele e dividido em paginas de 4 KB.
//   - memoria fisica (heap, 64 MB): dividida em quadros de 4 KB.
//   - area de troca (disco): guarda as paginas que sairam da memoria fisica.
//   - tabela de paginas: uma entrada por pagina virtual (quadro, bits P, R, M...).
//   - TLB: memoria associativa com as traducoes mais recentes.
//
// Cada acesso (mem_read/mem_write) passa pela MMU simulada: primeiro a TLB;
// em caso de ausencia, a tabela de paginas; se a pagina nao estiver na memoria,
// ocorre uma falta de pagina e ela e trazida do disco, removendo outra pagina
// se nao houver quadro livre.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "memory.h"

#define HEAP_SIZE   (64 * 1024 * 1024) // memoria fisica: 64 MB
#define MAX_QUADROS (HEAP_SIZE / PAGE_SIZE) // 16384 quadros
#define VIRT_SIZE   (128 * 1024 * 1024) // espaco virtual: 128 MB
#define NUM_PAGINAS (VIRT_SIZE / PAGE_SIZE) // 32768 paginas

#define INTERVALO_RELOGIO 8
#define TAU 6

static char heap[HEAP_SIZE] __attribute__((aligned(PAGE_SIZE)));  // memoria fisica
static char disco[VIRT_SIZE];  // area de troca

// Estruturas da paginacao :

// entrada da tabela de paginas
typedef struct {
    int  quadro;
    int  presente;
    int  somente_leitura;
    int  modificada;
    int  referenciada;
    int  usos;
    int  no_disco;
    long carga;
    long ultimo_uso;
} pte_t;

static pte_t tabela[NUM_PAGINAS];

static int quadro_pagina[MAX_QUADROS]; 
static int num_quadros; 
static int ponteiro_relogio;

// entrada da TLB
typedef struct {
    int valida;
    int pagina;
    int quadro;
    int somente_leitura;
} tlb_t;

static tlb_t tlb[TLB_SIZE];
static int tlb_proxima;                 // proxima entrada a substituir (circular)

static politica_t politica;
static long contador_carga;
static unsigned int semente;            // para o sorteio do NRU

static const long *futuro;              // sequencia futura de acessos (OTIMO)
static int n_futuro;
static long inicio_futuro;

static mem_stats_t st;

// ------------------------------------------------------------------
// Blocos do espaco virtual (alocador first-fit da Atividade 06)
// ------------------------------------------------------------------

#define MAX_BLOCKS 65536

typedef struct {
    long inicio; 
    int tamanho; // em bytes
    int livre; 
    int prev; 
    int next;
} bloco_t;

static bloco_t bloco[MAX_BLOCKS];
static int nao_usados[MAX_BLOCKS];
static int topo;
static int primeiro;
static int iniciado = 0;

static int novo_descritor(void)
{
    return topo == 0 ? -1 : nao_usados[--topo];
}

static void libera_descritor(int i)
{
    nao_usados[topo++] = i;
}

static void insere_depois(int b, int n)
{
    bloco[n].prev = b;
    bloco[n].next = bloco[b].next;
    bloco[bloco[b].next].prev = n;
    bloco[b].next = n;
}

static void remove_da_lista(int r)
{
    bloco[bloco[r].prev].next = bloco[r].next;
    bloco[bloco[r].next].prev = bloco[r].prev;
}

static int adjacentes(int b, int c)
{
    return bloco[b].inicio + bloco[b].tamanho == bloco[c].inicio;
}

// ------------------------------------------------------------------
// TLB
// ------------------------------------------------------------------

// procura a pagina na TLB (na pratica, todas as entradas sao comparadas ao mesmo tempo)
static int tlb_busca(int pagina)
{
    for (int i = 0; i < TLB_SIZE; i++)
        if (tlb[i].valida && tlb[i].pagina == pagina)
            return i;
    return -1;
}

// insere uma traducao, substituindo as entradas em ordem circular
static void tlb_insere(int pagina, int quadro, int somente_leitura)
{
    int i = tlb_proxima;
    tlb_proxima = (tlb_proxima + 1) % TLB_SIZE;
    tlb[i].valida = 1;
    tlb[i].pagina = pagina;
    tlb[i].quadro = quadro;
    tlb[i].somente_leitura = somente_leitura;
}

// remove a traducao de uma pagina (quando ela sai da memoria ou deixa de existir)
static void tlb_invalida(int pagina)
{
    int i = tlb_busca(pagina);
    if (i >= 0)
        tlb[i].valida = 0;
}

// ------------------------------------------------------------------
// Quadros e substituicao de paginas
// ------------------------------------------------------------------

// "interrupcao de relogio": limpa o bit R das paginas na memoria
static void tique_relogio(void)
{
    for (int q = 0; q < num_quadros; q++)
        if (quadro_pagina[q] >= 0)
            tabela[quadro_pagina[q]].referenciada = 0;
}

static int quadro_livre(void)
{
    for (int q = 0; q < num_quadros; q++)
        if (quadro_pagina[q] < 0)
            return q;
    return -1;
}

// quadro com o menor valor de carga (pagina mais antiga na memoria)
static int quadro_mais_antigo(void)
{
    int escolhido = 0;
    for (int q = 1; q < num_quadros; q++)
        if (tabela[quadro_pagina[q]].carga < tabela[quadro_pagina[escolhido]].carga)
            escolhido = q;
    return escolhido;
}

// quadro cuja pagina esta ha mais tempo sem ser usada
static int quadro_menos_usado(void)
{
    int escolhido = 0;
    for (int q = 1; q < num_quadros; q++)
        if (tabela[quadro_pagina[q]].ultimo_uso < tabela[quadro_pagina[escolhido]].ultimo_uso)
            escolhido = q;
    return escolhido;
}

// escolhe o quadro cuja pagina sera removida (todos os quadros estao ocupados)
static int escolhe_vitima(void)
{
    switch (politica) {

    case FIFO:
        // a pagina que entrou ha mais tempo
        return quadro_mais_antigo();

    case SEGUNDA_CHANCE:
        // a mais antiga; se R = 1, limpa R e a coloca no fim da fila
        for (;;) {
            int q = quadro_mais_antigo();
            pte_t *p = &tabela[quadro_pagina[q]];
            if (!p->referenciada)
                return q;
            p->referenciada = 0;
            p->carga = contador_carga++;
        }

    case RELOGIO:
        // o ponteiro gira pelos quadros: R = 1 ganha nova chance, R = 0 sai
        for (;;) {
            int q = ponteiro_relogio;
            pte_t *p = &tabela[quadro_pagina[q]];
            ponteiro_relogio = (ponteiro_relogio + 1) % num_quadros;
            if (!p->referenciada)
                return q;
            p->referenciada = 0;
        }

    case LRU:
        // a pagina que esta ha mais tempo sem ser usada
        return quadro_menos_usado();

    case NRU: {
        // sorteia uma pagina da classe mais baixa nao vazia (classe = 2R + M)
        int menor = 4, candidatos[MAX_QUADROS], n = 0;
        for (int q = 0; q < num_quadros; q++) {
            pte_t *p = &tabela[quadro_pagina[q]];
            int classe = 2 * p->referenciada + p->modificada;
            if (classe < menor) {
                menor = classe;
                n = 0;
            }
            if (classe == menor)
                candidatos[n++] = q;
        }
        return candidatos[rand_r(&semente) % n];
    }

    case OTIMO: {
        // a pagina que sera usada mais tarde (ou nunca mais)
        if (futuro == NULL)
            return quadro_mais_antigo();   // sem o futuro, nao ha como aplicar
        long atual = st.acessos - 1 - inicio_futuro;
        int escolhido = 0;
        long mais_distante = -1;
        for (int q = 0; q < num_quadros; q++) {
            int pagina = quadro_pagina[q];
            long proximo = n_futuro;       // "nunca mais" = depois do fim
            for (long i = atual + 1; i < n_futuro; i++)
                if (futuro[i] / PAGE_SIZE == pagina) {
                    proximo = i;
                    break;
                }
            if (proximo > mais_distante) {
                mais_distante = proximo;
                escolhido = q;
            }
        }
        return escolhido;
    }

    case CONJUNTO_TRABALHO: {
        // remove uma pagina fora do conjunto de trabalho (R = 0 e sem uso ha mais
        // de TAU acessos); se nao houver, a mais antiga com R = 0; senao, a LRU
        long agora = st.acessos;
        int antiga_r0 = -1;
        for (int q = 0; q < num_quadros; q++) {
            pte_t *p = &tabela[quadro_pagina[q]];
            if (p->referenciada)
                continue;
            if (agora - p->ultimo_uso > TAU)
                return q;
            if (antiga_r0 < 0 || p->ultimo_uso < tabela[quadro_pagina[antiga_r0]].ultimo_uso)
                antiga_r0 = q;
        }
        return antiga_r0 >= 0 ? antiga_r0 : quadro_menos_usado();
    }
    }
    return 0;
}

// tira a pagina do quadro; se foi modificada, grava antes na area de troca
static void remove_pagina(int pagina)
{
    pte_t *p = &tabela[pagina];
    if (p->modificada) {
        memcpy(disco + (long)pagina * PAGE_SIZE, heap + (long)p->quadro * PAGE_SIZE, PAGE_SIZE);
        p->no_disco = 1;
        st.escritas_disco++;
    }
    quadro_pagina[p->quadro] = -1;
    p->presente = 0;
    p->referenciada = 0;
    p->modificada = 0;
    tlb_invalida(pagina);
}

// trata a falta de pagina: arruma um quadro e traz a pagina para ele
static void carrega_pagina(int pagina)
{
    int q = quadro_livre();
    if (q < 0) {
        q = escolhe_vitima();
        remove_pagina(quadro_pagina[q]);
    }

    pte_t *p = &tabela[pagina];
    if (p->no_disco) {
        memcpy(heap + (long)q * PAGE_SIZE, disco + (long)pagina * PAGE_SIZE, PAGE_SIZE);
        st.leituras_disco++;
    } else {
        memset(heap + (long)q * PAGE_SIZE, 0, PAGE_SIZE);  // pagina nova: zerada
    }

    quadro_pagina[q] = pagina;
    p->quadro = q;
    p->presente = 1;
    p->referenciada = 0;
    p->modificada = 0;
    p->carga = contador_carga++;
    p->ultimo_uso = st.acessos;
}

// ------------------------------------------------------------------
// MMU: traducao de endereco virtual para endereco fisico
// ------------------------------------------------------------------
static char *traduz(long addr, int escrita, int *erro)
{
    st.acessos++;
    if (st.acessos % INTERVALO_RELOGIO == 0)
        tique_relogio();

    if (addr < 0 || addr >= VIRT_SIZE) {
        st.seg_faults++;
        *erro = -1;
        return NULL;
    }

    int pagina = (int)(addr / PAGE_SIZE);
    int deslocamento = (int)(addr % PAGE_SIZE);
    pte_t *p = &tabela[pagina];
    int quadro, somente_leitura;

    int t = tlb_busca(pagina);
    if (t >= 0) {
        // acerto na TLB: o quadro vem direto dela, sem consultar a tabela
        st.tlb_acertos++;
        quadro = tlb[t].quadro;
        somente_leitura = tlb[t].somente_leitura;
    } else {
        // ausencia na TLB: consulta a tabela de paginas
        if (p->usos == 0) {
            st.seg_faults++;              // endereco invalido: falta de segmentacao
            *erro = -1;
            return NULL;
        }
        if (p->presente) {
            st.ausencias_leves++;         // soft miss: so atualiza a TLB
        } else {
            st.faltas_pagina++;           // hard miss: precisa ir ao disco
            carrega_pagina(pagina);
        }
        tlb_insere(pagina, p->quadro, p->somente_leitura);
        quadro = p->quadro;
        somente_leitura = p->somente_leitura;
    }

    if (escrita && somente_leitura) {
        st.falhas_protecao++;
        *erro = -2;
        return NULL;
    }

    // o hardware atualiza os bits R e M da pagina
    p->referenciada = 1;
    if (escrita)
        p->modificada = 1;
    p->ultimo_uso = st.acessos;

    *erro = 0;
    return heap + (long)quadro * PAGE_SIZE + deslocamento;
}

int mem_read(long addr, char *valor)
{
    int erro;
    char *fisico = traduz(addr, 0, &erro);
    if (fisico)
        *valor = *fisico;
    return erro;
}

int mem_write(long addr, char valor)
{
    int erro;
    char *fisico = traduz(addr, 1, &erro);
    if (fisico)
        *fisico = valor;
    return erro;
}

// ------------------------------------------------------------------
// Controle das paginas usadas pelos blocos
// ------------------------------------------------------------------

// a pagina deixou de ter blocos alocados: libera o quadro, sem gravar no disco
static void descarta_pagina(int pagina)
{
    pte_t *p = &tabela[pagina];
    if (p->presente) {
        quadro_pagina[p->quadro] = -1;
        tlb_invalida(pagina);
    }
    memset(p, 0, sizeof(pte_t));
}

// soma delta ao contador de usos de cada pagina da faixa [inicio, inicio + tamanho)
static void marca_paginas(long inicio, int tamanho, int delta)
{
    int primeira = (int)(inicio / PAGE_SIZE);
    int ultima = (int)((inicio + tamanho - 1) / PAGE_SIZE);
    for (int pg = primeira; pg <= ultima; pg++) {
        tabela[pg].usos += delta;
        if (tabela[pg].usos == 0)
            descarta_pagina(pg);
    }
}

// ------------------------------------------------------------------
// Funcoes da interface
// ------------------------------------------------------------------

void mem_init(politica_t pol, int quadros)
{
    politica = pol;
    num_quadros = (quadros <= 0 || quadros > MAX_QUADROS) ? MAX_QUADROS : quadros;

    memset(tabela, 0, sizeof(tabela));
    for (int q = 0; q < MAX_QUADROS; q++)
        quadro_pagina[q] = -1;
    memset(tlb, 0, sizeof(tlb));
    memset(&st, 0, sizeof(st));
    tlb_proxima = 0;
    ponteiro_relogio = 0;
    contador_carga = 0;
    semente = 12345;
    futuro = NULL;
    n_futuro = 0;

    // espaco virtual: um unico bloco livre
    topo = 0;
    for (int i = MAX_BLOCKS - 1; i >= 0; i--)
        nao_usados[topo++] = i;
    primeiro = novo_descritor();
    bloco[primeiro].inicio = 0;
    bloco[primeiro].tamanho = VIRT_SIZE;
    bloco[primeiro].livre = 1;
    bloco[primeiro].prev = primeiro;
    bloco[primeiro].next = primeiro;

    iniciado = 1;
}

long mem_alloc(int size)
{
    if (!iniciado)
        mem_init(LRU, 0);
    if (size <= 0 || size > VIRT_SIZE)
        return -1;

    size = ((size - 1) | 0x00000F) + 1;   // multiplo de 16 bytes

    // first-fit no espaco virtual
    int b = primeiro;
    do {
        if (bloco[b].livre && bloco[b].tamanho >= size)
            break;
        b = bloco[b].next;
    } while (b != primeiro);
    if (!bloco[b].livre || bloco[b].tamanho < size)
        return -1;

    if (bloco[b].tamanho > size) {
        int n = novo_descritor();
        if (n >= 0) {
            bloco[n].inicio = bloco[b].inicio + size;
            bloco[n].tamanho = bloco[b].tamanho - size;
            bloco[n].livre = 1;
            insere_depois(b, n);
            bloco[b].tamanho = size;
        }
    }
    bloco[b].livre = 0;

    // as paginas do bloco passam a ser validas (o quadro so e usado no primeiro acesso)
    marca_paginas(bloco[b].inicio, bloco[b].tamanho, +1);
    return bloco[b].inicio;
}

int mem_free(long addr)
{
    if (!iniciado)
        mem_init(LRU, 0);

    int b = primeiro;
    do {
        if (bloco[b].inicio == addr)
            break;
        b = bloco[b].next;
    } while (b != primeiro);
    if (bloco[b].inicio != addr || bloco[b].livre)
        return -1;

    bloco[b].livre = 1;
    marca_paginas(bloco[b].inicio, bloco[b].tamanho, -1);

    // coalescencia com os vizinhos livres
    int esq = bloco[b].prev;
    if (esq != b && bloco[esq].livre && adjacentes(esq, b)) {
        bloco[esq].tamanho += bloco[b].tamanho;
        remove_da_lista(b);
        libera_descritor(b);
        b = esq;
    }
    int dir = bloco[b].next;
    if (dir != b && bloco[dir].livre && adjacentes(b, dir)) {
        bloco[b].tamanho += bloco[dir].tamanho;
        remove_da_lista(dir);
        libera_descritor(dir);
    }
    return 0;
}

int mem_avail()
{
    if (!iniciado)
        mem_init(LRU, 0);
    int total = 0;
    int b = primeiro;
    do {
        if (bloco[b].livre)
            total += bloco[b].tamanho;
        b = bloco[b].next;
    } while (b != primeiro);
    return total;
}

int mem_protect(long addr, int size, int somente_leitura)
{
    if (addr < 0 || size <= 0 || addr + size > VIRT_SIZE)
        return -1;
    int primeira = (int)(addr / PAGE_SIZE);
    int ultima = (int)((addr + size - 1) / PAGE_SIZE);
    for (int pg = primeira; pg <= ultima; pg++)
        if (tabela[pg].usos == 0)
            return -1;
    for (int pg = primeira; pg <= ultima; pg++) {
        tabela[pg].somente_leitura = somente_leitura;
        int t = tlb_busca(pg);
        if (t >= 0)
            tlb[t].somente_leitura = somente_leitura;   // mantem a TLB coerente
    }
    return 0;
}

void mem_futuro(const long *enderecos, int n)
{
    futuro = enderecos;
    n_futuro = n;
    inicio_futuro = st.acessos;
}

void mem_stats(mem_stats_t *s)
{
    *s = st;
}

const char *mem_politica_nome(politica_t p)
{
    static const char *nomes[] = {
        "Otimo", "NRU", "FIFO", "Segunda chance", "Relogio", "LRU", "Conjunto de trabalho"
    };
    return nomes[p];
}

void mem_report()
{
    if (!iniciado)
        mem_init(LRU, 0);

    // blocos do espaco virtual
    long aloc = 0, livre = 0;
    int n_aloc = 0, n_livre = 0;
    int b = primeiro;
    do {
        if (bloco[b].livre) { livre += bloco[b].tamanho; n_livre++; }
        else                { aloc += bloco[b].tamanho; n_aloc++; }
        b = bloco[b].next;
    } while (b != primeiro);
    printf("virt: %ld KB allocated (%d blocks), %ld KB free (%d blocks)\n",
           aloc / 1024, n_aloc, livre / 1024, n_livre);
    b = primeiro;
    do {
        printf("virt: block %d: 0x%08lx - 0x%08lx %s prev %d next %d size %d\n",
               b, bloco[b].inicio, bloco[b].inicio + bloco[b].tamanho - 1,
               bloco[b].livre ? "FREE" : "aloc", bloco[b].prev, bloco[b].next,
               bloco[b].tamanho);
        b = bloco[b].next;
    } while (b != primeiro);

    // quadros ocupados (no maximo 16 linhas)
    int usados = 0;
    for (int q = 0; q < num_quadros; q++)
        if (quadro_pagina[q] >= 0)
            usados++;
    printf("fis:  %d de %d quadros ocupados (substituicao: %s)\n",
           usados, num_quadros, mem_politica_nome(politica));
    int mostrados = 0;
    for (int q = 0; q < num_quadros && mostrados < 16; q++) {
        int pg = quadro_pagina[q];
        if (pg < 0)
            continue;
        printf("fis:  quadro %d: pagina %d  R=%d M=%d %s\n", q, pg,
               tabela[pg].referenciada, tabela[pg].modificada,
               tabela[pg].somente_leitura ? "somente leitura" : "leitura/escrita");
        mostrados++;
    }

    // TLB
    printf("tlb: ");
    int vazia = 1;
    for (int i = 0; i < TLB_SIZE; i++)
        if (tlb[i].valida) {
            printf("[pag %d -> quadro %d] ", tlb[i].pagina, tlb[i].quadro);
            vazia = 0;
        }
    printf("%s\n", vazia ? "(vazia)" : "");

    // estatisticas
    printf("stats: %ld acessos | TLB: %ld acertos, %ld ausencias leves | "
           "%ld faltas de pagina | %ld seg faults | %ld falhas de protecao | "
           "disco: %ld escritas, %ld leituras\n",
           st.acessos, st.tlb_acertos, st.ausencias_leves, st.faltas_pagina,
           st.seg_faults, st.falhas_protecao, st.escritas_disco, st.leituras_disco);
}
