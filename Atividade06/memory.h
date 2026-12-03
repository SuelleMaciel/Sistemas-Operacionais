#ifndef MEMORY_H
#define MEMORY_H

void mem_init();
void *mem_alloc(int size);
int mem_free(void *addr);
int mem_avail();
void mem_report();

#endif