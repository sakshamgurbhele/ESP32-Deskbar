#pragma once
#include <stdint.h>
#define ESP_OK 0
#define ESP_IPADDR_TYPE_V4 0
#define IPSTR "%d.%d.%d.%d"
#define IP2STR(a) (int)((a)->addr & 255), (int)((a)->addr >> 8 & 255), (int)((a)->addr >> 16 & 255), (int)((a)->addr >> 24 & 255)
typedef struct { const char *key, *value; } mdns_txt_item_t;
typedef struct mdns_ip_addr_s { struct { int type; union { struct { uint32_t addr; } ip4; } u_addr; } addr; struct mdns_ip_addr_s *next; } mdns_ip_addr_t;
typedef struct mdns_result_s { struct mdns_result_s *next; mdns_txt_item_t *txt; size_t txt_count; uint16_t port; mdns_ip_addr_t *addr; } mdns_result_t;
int mdns_query_ptr(const char *s, const char *p, uint32_t ms, size_t max, mdns_result_t **out);
static inline void mdns_query_results_free(mdns_result_t *r) { (void)r; }
