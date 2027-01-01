/* muser on the FM-1: what the platform (fm1-base) needs to know of the app */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "MUSER"
#define APP_SPLASH_RGB RGB(242, 120, 72)
#define APP_BLOCK 256u
#define APP_TOUCH

enum { OBJ_PANEL, OBJ_USER, OBJ_NOBJ };      /* the panel calibration is the platform's; what SAVE keeps */
#define APP_STORE_MAP {0xDC000u, 0xDE000u}
#include "tables_tag.h"
#define APP_COMPANION_EXTRAS "muser=4;tables=" TABLES_TAG        /* for web/: what banks it takes. muser: one more with a new BANK_MAGIC or BANK_LAYOUT, or when sounds need a newer engine */
#define APP_BANK_BYTES 0x45000u  /* the sound bank: 0x97000 up to the store */

#define APP_FILES
int app_file(uint32_t i, plat_file_info_t *f);
int app_file_read(uint32_t i, uint32_t off, uint8_t *dst, uint32_t n);
int app_file_begin(uint32_t i, uint32_t size);
int app_file_write(uint32_t i, uint32_t off, const uint8_t *src, uint32_t n);
int app_file_commit(uint32_t i, uint32_t size, uint32_t crc);
int app_file_delete(uint32_t i);
int app_file_busy(void);

void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);

#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
