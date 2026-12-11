// main.c - teste curto da paginacao com TLB e algoritmos de substituicao
#include <stdio.h>
#include "memory.h"

static void mostra_stats(const char *titulo)
{
    mem_stats_t s;
    mem_stats(&s);
    printf("%-34s acessos %3ld | TLB: %3ld acertos, %2ld ausencias leves | %2ld faltas de pagina\n",
           titulo, s.acessos, s.tlb_acertos, s.ausencias_leves, s.faltas_pagina);
}

int main(void)
{
    char c;

    // ---- TLB e paginacao por demanda ----
    printf("--- TLB e paginacao por demanda ---\n");
    mem_init(LRU, 0);
    long bloco = mem_alloc(20 * PAGE_SIZE);        // 20 paginas virtuais

    for (int i = 0; i < 100; i++)                  // 100 acessos a mesma pagina
        mem_read(bloco + i, &c);
    mostra_stats("100 acessos a 1 pagina:");

    for (int pg = 0; pg < 20; pg++)                // 1 acesso a cada uma das 20 paginas
        mem_read(bloco + (long)pg * PAGE_SIZE, &c);
    mostra_stats("+ 1 acesso a cada uma das 20:");

    mem_read(bloco, &c);                           // pagina 0: na memoria, fora da TLB
    mostra_stats("+ volta a pagina 0:");

    printf("Leitura de endereco nao alocado:   %s\n",
           mem_read(bloco + 50L * PAGE_SIZE, &c) == -1 ? "falta de segmentacao" : "?");
    mem_protect(bloco, PAGE_SIZE, 1);
    printf("Escrita em pagina somente leitura: %s\n",
           mem_write(bloco, 'X') == -2 ? "falha de protecao" : "?");

    // ---- comparacao dos algoritmos de substituicao ----
    int refs[] = {7, 0, 1, 2, 0, 3, 0, 4, 2, 3, 0, 3, 2, 1, 2, 0, 1, 7, 0, 1};
    int n = sizeof refs / sizeof refs[0];
    printf("\n--- Algoritmos de substituicao (3 quadros) ---\nReferencias: ");
    for (int i = 0; i < n; i++)
        printf("%d ", refs[i]);
    printf("\n");

    for (politica_t pol = OTIMO; pol <= CONJUNTO_TRABALHO; pol++) {
        mem_init(pol, 3);
        long base = mem_alloc(8 * PAGE_SIZE);
        long enderecos[20];
        for (int i = 0; i < n; i++)
            enderecos[i] = base + (long)refs[i] * PAGE_SIZE;
        mem_futuro(enderecos, n);                  // usado so pelo Otimo
        for (int i = 0; i < n; i++)
            mem_read(enderecos[i], &c);
        mem_stats_t s;
        mem_stats(&s);
        printf("%-21s %2ld faltas de pagina\n", mem_politica_nome(pol), s.faltas_pagina);
    }
    return 0;
}