#include "../dc_store.h"
#include "nvs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
typedef struct { char key[16]; unsigned char bytes[32000]; size_t size; } entry;
static entry entries[30];
static int used, fail_commit, fail_write;
static int writes;
esp_err_t nvs_flash_init(void) { return ESP_OK; }
esp_err_t nvs_open(const char *s, int m, nvs_handle_t *h) { (void)s; (void)m; *h=1; return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return fail_commit ? ESP_FAIL : ESP_OK; }
esp_err_t nvs_get_blob(nvs_handle_t h,const char *key,void *data,size_t *size) {
 (void)h;
 for(int i=0;i<used;i++) if(!strcmp(entries[i].key,key)) {
  if(data) { if(*size<entries[i].size) return ESP_FAIL; memcpy(data,entries[i].bytes,entries[i].size); }
  *size=entries[i].size; return ESP_OK;
 }
 return ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_set_blob(nvs_handle_t h,const char *key,const void *data,size_t size) {
 (void)h; writes++; if(fail_write) return ESP_FAIL;
 int i; for(i=0;i<used;i++) if(!strcmp(entries[i].key,key)) break;
 if(i==used) { assert(used<30); used++; strcpy(entries[i].key,key); }
 assert(size<=32000); memcpy(entries[i].bytes,data,size); entries[i].size=size; return ESP_OK;
}
int main(void) {
 assert(dc_store_init()==ESP_OK);
 dc_meta_t meta; dc_store_load_meta(&meta);
 unsigned char states[5040]={0}; states[0]=33; meta.cursor[0]=1;
 unsigned char session[900]={7,8,9};
 assert(dc_store_checkpoint(&meta,states,5040,session,sizeof session)==ESP_OK);
 dc_meta_t restored; assert(dc_store_load_meta(&restored)); assert(restored.cursor[0]==1);
 unsigned char *loaded=dc_store_load_book(0,5040); assert(loaded[0]==33); free(loaded);
 unsigned char again[900]; assert(dc_store_resume(again,sizeof again,0,5040)); assert(!memcmp(again,session,sizeof session));
 fail_write=1; meta.cursor[0]=2; assert(dc_store_checkpoint(&meta,states,5040,session,sizeof session)!=ESP_OK);
 assert(dc_store_load_meta(&restored)); assert(restored.cursor[0]==1); fail_write=0;
 dc_store_mark_dirty(0); fail_commit=1; assert(dc_store_flush(0,states,5040)==0);
 int before=writes; fail_commit=0; assert(dc_store_flush(0,states,5040)==1); assert(writes>before);
 assert(!dc_store_calendar_ready());
 meta.day_anchor=1797955200LL;
 assert(dc_store_checkpoint(&meta,states,5040,session,sizeof session)==ESP_OK);
 fail_write=1; assert(dc_store_calendar_enable()!=ESP_OK); assert(!dc_store_calendar_ready()); fail_write=0;
 assert(dc_store_calendar_enable()==ESP_OK); assert(dc_store_calendar_ready());
 assert(dc_store_load_meta(&restored)); assert(restored.cursor[0]==2); assert(restored.day_index==meta.day_index);
 assert(dc_store_resume(again,sizeof again,0,5040)); assert(!memcmp(again,session,sizeof session));
 meta.book=1; dc_store_save_meta(&meta); assert(dc_store_load_meta(&restored)); assert(restored.book==1);
 assert(dc_store_resume(again,sizeof again,0,5040)); assert(again[0]==0);
 // Extended checkpoint migrates legacy state without changing vocabulary progress.
 meta.book=0; unsigned char wrong[5040]={0}; wrong[5]=32;
 assert(dc_store_checkpoint_wrong(&meta,states,5040,session,sizeof session,wrong)==ESP_OK);
 loaded=dc_store_load_wrong(0,5040); assert(loaded[5]==32); free(loaded);
 assert(dc_store_resume(again,sizeof again,0,5040)); assert(!memcmp(again,session,sizeof session));
 loaded=dc_store_load_book(0,5040); assert(loaded[0]==33); free(loaded);
 fail_write=1; wrong[5]=0;
 assert(dc_store_checkpoint_wrong(&meta,states,5040,session,sizeof session,wrong)!=ESP_OK);
 loaded=dc_store_load_wrong(0,5040); assert(loaded[5]==32); free(loaded); fail_write=0;
 wrong[5]=32; assert(dc_store_save_wrong(0,wrong,5040)==ESP_OK);
 meta.book=1; assert(dc_store_checkpoint_wrong(&meta,states,3200,session,sizeof session,wrong)==ESP_OK);
 loaded=dc_store_load_wrong(0,5040); assert(loaded[5]==32); free(loaded);
 puts("ALL PASS (checkpoint roundtrip, failed-write preserves progress, commit retry, book change)");
}
