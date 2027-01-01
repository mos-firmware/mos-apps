/* Real stdio cache fixture acceptance: no no-op mock file operations. */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "../lurk_types.h"
#include "../lurk_store.h"
static void* ro_open(void* h,const char* p,uint32_t flags){(void)h;return flags==MOS_FILE_READ?fopen(p,"rb"):NULL;}
static int32_t ro_read(void*h,void*f,void*b,uint32_t n){(void)h;size_t got=fread(b,1,n,f);return ferror(f)?-1:(int32_t)got;}
static int32_t ro_write(void*h,void*f,const void*b,uint32_t n){(void)h;(void)f;(void)b;(void)n;return -1;}
static void ro_close(void*h,void*f){(void)h;fclose(f);}
static int64_t ro_size(void*h,void*f){(void)h;long at=ftell(f);if(at<0||fseek(f,0,SEEK_END))return -1;long end=ftell(f);if(fseek(f,at,SEEK_SET))return -1;return end;}
static mos_result_t ro_rename(void*h,const char*a,const char*b){(void)h;(void)a;(void)b;return MOS_ERR_DENIED;}
static mos_result_t ro_remove(void*h,const char*p){(void)h;(void)p;return MOS_ERR_DENIED;}
static lurk_state_t state;
static lurk_feed_t feed;
static lurk_thread_t thread;
int main(int argc,char**argv){
 if(argc!=2||chdir(argv[1]))return 2;
 struct mos_api api={.abi_version=MOS_ABI_VERSION,.struct_size=sizeof(struct mos_api),.caps=MOS_CAP_STORAGE,
 .file_open=ro_open,.file_read=ro_read,.file_write=ro_write,.file_close=ro_close,.file_size=ro_size,.file_rename=ro_rename,.file_remove=ro_remove};
 if(lurk_state_load(&api,&state)!=LURK_LOAD_OK||lurk_feed_load(&api,&feed)!=LURK_LOAD_OK){fprintf(stderr,"FAIL state/feed fixtures unreadable\n");return 1;}
 const char* ids[]={"p101","p102","k201"};
 for(unsigned i=0;i<3;i++){
  memset(&thread,0,sizeof(thread));lurk_load_status_t status=lurk_thread_load(&api,ids[i],&thread);
  if(status!=LURK_LOAD_OK||!lurk_thread_id_matches(&thread,ids[i])||!thread.post.body[0]||thread.comment_count<1){fprintf(stderr,"FAIL cached fixture %s: status=%d body=%zu comments=%d\n",ids[i],status,strlen(thread.post.body),thread.comment_count);return 1;}
 }
 puts("Lurk real-file cache fixtures: state/feed/3 threads PASS");return 0;
}
