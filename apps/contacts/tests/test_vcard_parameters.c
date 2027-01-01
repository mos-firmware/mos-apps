#include "../vcard.h"
#include <stdio.h>
#include <string.h>
static VcBook book;
static char output[VC_MAX_FILE];
int main(void) {
 const char *input="BEGIN:VCARD\r\nVERSION:3.0\r\nFN;LANGUAGE=fr:Emile\r\nN;LANGUAGE=fr:Dupont;Emile;;;\r\nTEL;TYPE=CELL,PREF:+331\r\nX-LABEL:raw,unknown\r\nEND:VCARD\r\n";
 bool parsed=vc_parse((const uint8_t*)input,strlen(input),&book);
 if(!parsed || book.read_only){
  size_t n=0;
  if(book.card_count!=1 || vc_write_book(&book,-1,-1,NULL,false,output,sizeof(output),&n)!=VC_WRITE_INVALID){fputs("FAIL readonly import can serialize or lost display card\n",stderr);return 1;}
  if(vc_parse(NULL,1,&book)||!book.read_only){fputs("FAIL nonempty null input accepted\n",stderr);return 1;}
  puts("PASS parameter import is visible/read-only; serializer and invalid input fail closed");return 0;
 }
 size_t n=0;VcWriteResult rc=vc_write_book(&book,-1,-1,NULL,false,output,sizeof(output)-1,&n);
 if(rc!=VC_WRITE_OK){puts("PASS unsupported property parameters refuse serialization");return 0;}
 output[n]=0;
 if(strstr(output,"FN;LANGUAGE=fr:")==NULL||strstr(output,"N;LANGUAGE=fr:")==NULL){fputs("FAIL round-trip silently discarded FN/N parameters\n",stderr);return 1;}
 puts("PASS FN/N parameters retained");return 0;
}
