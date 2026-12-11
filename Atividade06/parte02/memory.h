// memory.h - interface da gestao de memoria com paginacao
//
// Adaptacao do alocador da Atividade 06: os blocos agora sao alocados (first-fit)
// em um ESPACO DE ENDERECAMENTO VIRTUAL. Esse espaco e dividido em paginas, que
// sao mapeadas sob demanda em quadros da memoria fisica (o vetor heap). A traducao
// usa uma TLB e uma tabela de paginas; quando faltam quadros, uma pagina e
// escolhida para sair segundo o algoritmo de substituicao configurado.
#ifndef MEMORY_H
#define MEMORY_H

#define PAGE_SIZE 4096   // tamanho da pagina e do quadro, em bytes
#define TLB_SIZE  16     // numero de entradas da TLB

// algoritmos de substituicao de paginas
typedef enum {
    OTIMO,
    NRU,
    FIFO,
    SEGUNDA_CHANCE,
    RELOGIO,
    LRU,
    CONJUNTO_TRABALHO
} politica_t;

// estatisticas da paginacao
typedef struct {
    long acessos;
    long tlb_acertos;
    long ausencias_leves;
    long faltas_pagina;
    long seg_faults;
    long falhas_protecao;
    long escritas_disco;
    long leituras_disco;
} mem_stats_t;

// Inicia a memoria com o algoritmo de substituicao e o numero de quadros fisicos que podem ser usados
void mem_init(politica_t politica, int num_quadros);

// Retorna o endereco virtual do bloco ou -1 em caso de erro.
long mem_alloc(int size);

// libera o bloco que comeca no endereco virtual addr e retorna 0 ou -1
int mem_free(long addr);

// Memoria virtual livre em bytes
int mem_avail();

// Marca as paginas da faixa [addr, addr + size) como somente de leitura (1) ou leitura e escrita (0). Retorna 0 ou -1 se a faixa tiver pagina invalida
int mem_protect(long addr, int size, int somente_leitura);

// Leem e escrevem um byte no endereco virtual addr, passando pela MMU simulada.
// retornam 0 se der certo, -1 em falta de segmentacao (endereco invalido) ou -2 em falha de protecao (escrita em pagina somente de leitura).
int mem_read(long addr, char *valor);
int mem_write(long addr, char valor);

// Informa ao algoritmo OTIMO a sequencia de enderecos que serao acessados a seguir
// ele precisa conhecer o futuro, o que so e possivel em simulacao
void mem_futuro(const long *enderecos, int n);

// Copia as estatisticas atuais
void mem_stats(mem_stats_t *s);

// Nome do algoritmo de substituicao
const char *mem_politica_nome(politica_t p);

// Imprime blocos virtuais, quadros ocupados, TLB e estatisticas
void mem_report();

#endif
