// teste.c - testes da paginacao, da TLB e dos algoritmos de substituicao
#include <stdio.h>
#include <string.h>
#include "memory.h"

static int falhas = 0;

static void confere(int condicao, const char *descricao)
{
    printf("  [%s] %s\n", condicao ? " OK " : "FALHOU", descricao);
    if (!condicao)
        falhas++;
}

// grava uma string no espaco virtual, byte a byte
static void grava_string(long addr, const char *s)
{
    for (int i = 0; s[i]; i++)
        mem_write(addr + i, s[i]);
    mem_write(addr + (long)strlen(s), '\0');
}

// le uma string do espaco virtual
static void le_string(long addr, char *destino, int max)
{
    for (int i = 0; i < max - 1; i++) {
        mem_read(addr + i, &destino[i]);
        if (destino[i] == '\0')
            return;
    }
    destino[max - 1] = '\0';
}

// executa uma sequencia de referencias a paginas e devolve o numero de faltas
static long roda_referencias(politica_t pol, int quadros, const int *paginas, int n)
{
    long enderecos[64];
    mem_init(pol, quadros);
    long base = mem_alloc(8 * PAGE_SIZE);          // paginas 0 a 7
    for (int i = 0; i < n; i++)
        enderecos[i] = base + (long)paginas[i] * PAGE_SIZE;
    mem_futuro(enderecos, n);                       // usado apenas pelo OTIMO
    for (int i = 0; i < n; i++) {
        char c;
        mem_read(enderecos[i], &c);
    }
    mem_stats_t s;
    mem_stats(&s);
    return s.faltas_pagina;
}

int main(void)
{
    mem_stats_t s;
    char texto[64];

    // --------------------------------------------------------------
    printf("\n=== 1. Paginacao por demanda e TLB ===\n");
    mem_init(LRU, 0);
    long a = mem_alloc(100);
    long b = mem_alloc(5000);          // ocupa mais de uma pagina
    confere(a == 0 && b == 112, "blocos alocados no espaco virtual com first-fit (como na Atividade 06)");
    mem_stats(&s);
    confere(s.faltas_pagina == 0, "alocar nao ocupa quadros: as paginas so sao carregadas no primeiro acesso");

    grava_string(a, "Sistemas Operacionais");
    le_string(a, texto, sizeof texto);
    confere(strcmp(texto, "Sistemas Operacionais") == 0, "o texto gravado e lido de volta pela traducao de enderecos");
    mem_stats(&s);
    confere(s.faltas_pagina == 1, "so o primeiro acesso a pagina 0 gera falta de pagina (ausencia completa)");
    confere(s.tlb_acertos == s.acessos - 1, "os demais acessos a mesma pagina sao resolvidos pela TLB");
    mem_report();

    // --------------------------------------------------------------
    printf("\n=== 2. Ausencia leve: pagina na memoria, mas fora da TLB ===\n");
    mem_init(LRU, 0);
    long grande = mem_alloc(20 * PAGE_SIZE);        // 20 paginas > 16 entradas da TLB
    char c;
    for (int pg = 0; pg < 20; pg++)
        mem_read(grande + (long)pg * PAGE_SIZE, &c);
    mem_stats(&s);
    long leves_antes = s.ausencias_leves;
    mem_read(grande, &c);                           // pagina 0 saiu da TLB, mas esta na memoria
    mem_stats(&s);
    confere(s.faltas_pagina == 20, "20 paginas acessadas pela primeira vez: 20 faltas de pagina");
    confere(s.ausencias_leves == leves_antes + 1, "voltar a pagina 0 gera uma ausencia leve (so atualiza a TLB)");

    // --------------------------------------------------------------
    printf("\n=== 3. Falta de segmentacao e falha de protecao ===\n");
    mem_init(LRU, 0);
    long x = mem_alloc(64);
    confere(mem_read(50 * PAGE_SIZE, &c) == -1, "ler uma pagina nunca alocada gera falta de segmentacao");
    confere(mem_write(x, 'A') == 0, "escrever em um bloco valido funciona");
    mem_protect(x, 64, 1);
    confere(mem_write(x, 'B') == -2, "escrever em pagina somente de leitura gera falha de protecao");
    confere(mem_read(x, &c) == 0 && c == 'A', "a leitura continua permitida e o valor nao mudou");
    mem_free(x);
    confere(mem_read(x, &c) == -1, "depois do mem_free, o endereco passa a ser invalido");

    // --------------------------------------------------------------
    printf("\n=== 4. Integridade dos dados com substituicao (4 quadros, 8 paginas) ===\n");
    for (politica_t pol = OTIMO; pol <= CONJUNTO_TRABALHO; pol++) {
        mem_init(pol, 4);
        long base = mem_alloc(8 * PAGE_SIZE);
        // sequencia de acessos que vem a seguir (gravacao e depois leitura), para o OTIMO
        static long seq[128];
        int k = 0;
        for (int rodada = 0; rodada < 2; rodada++)
            for (int pg = 0; pg < 8; pg++)
                for (int i = 0; i < PAGE_SIZE; i += 512)
                    seq[k++] = base + (long)pg * PAGE_SIZE + i;
        mem_futuro(seq, k);
        // grava um padrao diferente em cada pagina: forca remocoes e gravacoes no disco
        for (int pg = 0; pg < 8; pg++)
            for (int i = 0; i < PAGE_SIZE; i += 512)
                mem_write(base + (long)pg * PAGE_SIZE + i, (char)('a' + pg));
        // le tudo de novo e confere
        int ok = 1;
        for (int pg = 0; pg < 8; pg++)
            for (int i = 0; i < PAGE_SIZE; i += 512) {
                mem_read(base + (long)pg * PAGE_SIZE + i, &c);
                if (c != 'a' + pg)
                    ok = 0;
            }
        mem_stats(&s);
        char desc[128];
        snprintf(desc, sizeof desc, "%-20s dados intactos (%ld faltas, %ld paginas gravadas no disco)",
                 mem_politica_nome(pol), s.faltas_pagina, s.escritas_disco);
        confere(ok && s.escritas_disco > 0, desc);
    }
    printf("\nEstado final da ultima execucao (conjunto de trabalho):\n");
    mem_report();

    // --------------------------------------------------------------
    printf("\n=== 5. Comparacao dos algoritmos (sequencia classica, 3 quadros) ===\n");
    int refs[] = {7, 0, 1, 2, 0, 3, 0, 4, 2, 3, 0, 3, 2, 1, 2, 0, 1, 7, 0, 1};
    int n = sizeof refs / sizeof refs[0];
    printf("  Referencias: ");
    for (int i = 0; i < n; i++)
        printf("%d ", refs[i]);
    printf("\n");
    long faltas[7];
    for (politica_t pol = OTIMO; pol <= CONJUNTO_TRABALHO; pol++) {
        faltas[pol] = roda_referencias(pol, 3, refs, n);
        printf("  %-20s %2ld faltas de pagina\n", mem_politica_nome(pol), faltas[pol]);
    }
    confere(faltas[OTIMO] == 9, "Otimo: 9 faltas (valor dos livros)");
    confere(faltas[FIFO] == 15, "FIFO: 15 faltas (valor dos livros)");
    confere(faltas[LRU] == 12, "LRU: 12 faltas (valor dos livros)");
    int menor = 1;
    for (politica_t pol = NRU; pol <= CONJUNTO_TRABALHO; pol++)
        if (faltas[pol] < faltas[OTIMO])
            menor = 0;
    confere(menor, "nenhum algoritmo tem menos faltas que o Otimo");

    // --------------------------------------------------------------
    printf("\n=== 6. Anomalia de Belady no FIFO ===\n");
    int belady[] = {1, 2, 3, 4, 1, 2, 5, 1, 2, 3, 4, 5};
    long f3 = roda_referencias(FIFO, 3, belady, 12);
    long f4 = roda_referencias(FIFO, 4, belady, 12);
    printf("  FIFO com 3 quadros: %ld faltas | com 4 quadros: %ld faltas\n", f3, f4);
    confere(f3 == 9 && f4 == 10, "com mais quadros, o FIFO teve MAIS faltas (anomalia de Belady)");

    printf("\n%s (%d falha(s))\n", falhas ? "ALGUM TESTE FALHOU" : "TODOS OS TESTES PASSARAM", falhas);
    return falhas != 0;
}
