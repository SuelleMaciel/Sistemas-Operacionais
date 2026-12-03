// memory.c - implementacao da gestao de memoria
//
// A heap e um grande vetor estatico de bytes, dividido em blocos de tamanho
// variavel. Cada bloco (livre ou alocado) e descrito por um descritor, guardado
// em um vetor de descritores. Os blocos formam uma lista circular duplamente
// encadeada, na ordem dos enderecos (prev = vizinho da esquerda, next = vizinho
// da direita). A alocacao usa o algoritmo first-fit.

#include <stdio.h>
#include <stdint.h>
#include <inttypes.h>
#include "memory.h"

#define HEAP_SIZE 64*1024*1024

static char heap[HEAP_SIZE] __attribute__((aligned(16)));

#define MAX_BLOCKS 65536

typedef struct {
    char *inicio;
    int tamanho;
    int livre;
    int prev; 
    int next;
} bloco_t;

static bloco_t bloco[MAX_BLOCKS];

static int nao_usados[MAX_BLOCKS];
static int topo = 0;

static int primeiro = 0;
static int iniciado = 0;

// métodos auxiliares
static int novo_descritor(void)
{
    if (topo == 0)
        return -1;
    return nao_usados[--topo];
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

//inicia a memória
void mem_init()
{
    topo = 0;
    for (int i = MAX_BLOCKS - 1; i >= 0; i--)
        nao_usados[topo++] = i;

    primeiro = novo_descritor();
    bloco[primeiro].inicio = heap;
    bloco[primeiro].tamanho = HEAP_SIZE;
    bloco[primeiro].livre = 1;
    bloco[primeiro].prev = primeiro;
    bloco[primeiro].next = primeiro;

    iniciado = 1;
}

// aloca a memória (first-fit)
void *mem_alloc(int size)
{
    if (!iniciado)
        mem_init();

    if (size <= 0 || size > HEAP_SIZE)
        return NULL;

    size = ((size - 1) | 0x00000F) + 1;

    int b = primeiro;
    do {
        if (bloco[b].livre && bloco[b].tamanho >= size)
            break;
        b = bloco[b].next;
    } while (b != primeiro);

    if (!bloco[b].livre || bloco[b].tamanho < size)
        return NULL;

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

    return bloco[b].inicio;
}

// libera memoria

int mem_free(void *addr)
{
    if (!iniciado)
        mem_init();

    if (addr == NULL)
        return -1;

    int b = primeiro;
    do {
        if (bloco[b].inicio == (char *)addr)
            break;
        b = bloco[b].next;
    } while (b != primeiro);

    if (bloco[b].inicio != (char *)addr)
        return -1;

    if (bloco[b].livre)
        return -1;

    bloco[b].livre = 1;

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

// memória total disponível
int mem_avail()
{
    if (!iniciado)
        mem_init();

    int total = 0;
    int b = primeiro;
    do {
        if (bloco[b].livre)
            total += bloco[b].tamanho;
        b = bloco[b].next;
    } while (b != primeiro);
    return total;
}

// relatorio de uso da memoria
void mem_report()
{
    if (!iniciado)
        mem_init();

    long aloc_bytes = 0, livre_bytes = 0;
    int aloc_blocos = 0, livre_blocos = 0;
    int b = primeiro;
    do {
        if (bloco[b].livre) {
            livre_bytes += bloco[b].tamanho;
            livre_blocos++;
        } else {
            aloc_bytes += bloco[b].tamanho;
            aloc_blocos++;
        }
        b = bloco[b].next;
    } while (b != primeiro);

    printf("heap: %ld KB allocated (%d blocks), %ld KB free (%d blocks)\n",
           aloc_bytes / 1024, aloc_blocos, livre_bytes / 1024, livre_blocos);

    b = primeiro;
    do {
        uintptr_t ini = (uintptr_t)bloco[b].inicio;
        uintptr_t fim = ini + bloco[b].tamanho - 1;
        printf("heap: block %d: 0x%016" PRIxPTR " - 0x%016" PRIxPTR
               " %s prev %d next %d size %d\n",
               b, ini, fim, bloco[b].livre ? "FREE" : "aloc",
               bloco[b].prev, bloco[b].next, bloco[b].tamanho);
        b = bloco[b].next;
    } while (b != primeiro);
}