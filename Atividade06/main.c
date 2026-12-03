#include <stdio.h>
#include "memory.h"

int main(void)
{
    mem_init();

    // aloca 4 blocos, como na figura do enunciado
    char *b0 = mem_alloc(100);   // 112 bytes
    char *b1 = mem_alloc(200);   // 208 bytes
    char *b2 = mem_alloc(300);   // 304 bytes
    char *b3 = mem_alloc(16);
    printf("--- Depois de alocar 4 blocos ---\n");
    mem_report();

    // os dois blocos livres vizinhos se fundem
    mem_free(b1);
    mem_free(b2);
    printf("\n--- Depois de liberar b1 e b2 ---\n");
    mem_report();

    // a heap volta a ser um unico bloco livre
    mem_free(b0);
    mem_free(b3);
    printf("\n--- Depois de liberar todos ---\n");
    mem_report();

    printf("\nMemoria livre: %d bytes\n", mem_avail());
    return 0;
}