from pathlib import Path
import subprocess
import tempfile
s=(Path(__file__).resolve().parents[1] / 'dc_ui.c').read_text()
def extract(a,b):return s[s.index(a):s.index(b,s.index(a))]
types=extract('typedef struct {\n    uint32_t magic;','static void show_home(void);')
flush=extract('bool dc_ui_flush(void) {','// 把当前词书')
restore=extract('static bool restore_session(','static void start_session(void) {')
retry=extract('static void requeue_current(void) {','static void answer_current(void) {')
code='''#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#define ESP_LOGI(...) ((void)0)
#define ESP_OK 0
#define SESSION_CAP 200
static struct {int book;} s_meta;
typedef struct {uint16_t idx;uint8_t wrongs;} qitem_t;
static qitem_t s_queue[200];
static uint8_t states[100],wrong[100],*s_states=states,*s_wrong=wrong;
static int s_count=100,s_q_len,s_q_pos,s_sess_answered,s_sess_correct,s_sess_new,s_since_flush;
static bool s_wrong_mode;
'''+types+'''
static session_bundle_t committed;
static int dc_store_flush(int book,const uint8_t *st,int count){(void)book;(void)st;(void)count;return 0;}
static int dc_store_checkpoint_wrong(const void*m,const uint8_t*st,int count,const void*b,size_t length,const uint8_t*w){
 (void)m;(void)st;(void)count;(void)w;assert(length==sizeof(committed));memcpy(&committed,b,length);return 0;}
'''+flush+restore+retry+'''
int main(void){
 s_ready=true;s_q_len=20;s_q_pos=0;
 for(int i=0;i<20;i++)s_queue[i]=(qitem_t){i,0};
 s_queue[0].wrongs=1;requeue_current();assert(s_q_len==21&&s_queue[20].idx==0&&(s_queue[20].wrongs&RETRY_FLAG));
 requeue_current();assert(s_q_len==21);
 for(int i=1;i<20;i++){s_q_pos=i;s_queue[i].wrongs=1;requeue_current();}
 assert(s_q_len==40);
 s_q_pos=20;requeue_current();assert(s_q_len==40);
 s_q_pos=3;assert(switch_session(true));assert(s_wrong_mode&&s_q_len==0);
 s_q_len=10;s_q_pos=2;for(int i=0;i<10;i++)s_queue[i]=(qitem_t){50+i,0};
 assert(switch_session(false));assert(!s_wrong_mode&&s_q_len==40&&s_q_pos==3&&s_queue[20].idx==0);
 assert(switch_session(true));assert(s_wrong_mode&&s_q_len==10&&s_q_pos==2&&s_queue[0].idx==50);
 assert(dc_ui_flush());memset(&s_sessions,0,sizeof(s_sessions));s_sessions=committed;
 assert(restore_session(&s_sessions.rounds[0])&&s_q_len==40&&s_q_pos==3);
 assert(restore_session(&s_sessions.rounds[1])&&s_q_len==10&&s_q_pos==2);
 saved_session_t bad=s_sessions.rounds[0];bad.queue[0].idx=101;assert(!restore_session(&bad));
 puts("PASS: 20 base words + exactly one tail retry per mistake; independent normal/wrong rounds survive save/restore");
}
'''
with tempfile.TemporaryDirectory(prefix="passport-mistakes-") as directory:
    source = Path(directory) / "flow.c"
    binary = Path(directory) / "flow"
    source.write_text(code)
    subprocess.run(['cc', '-Wall', '-Wextra', str(source), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
