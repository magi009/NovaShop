"""Run: python3 tests/search_host.py (Linux, cc and libcurl development headers)."""
from pathlib import Path
import subprocess, tempfile, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
checkout=Path(__file__).resolve().parents[1]
s=(checkout/'source/main.c').read_text()
u=(checkout/'source/ui.h').read_text()
def between(s,a,b): return s[s.index(a):s.index(b,s.index(a))]
pre=r'''
#include <assert.h>
#include <curl/curl.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
#include <strings.h>
typedef struct { uint64_t size; int has_size,has_hash,conflict; unsigned char sha[32]; } DownloadExpected;
static int pad;
enum { HidNpadButton_B=1 };
static void padUpdate(int *p){ (void)p; }
static int appletMainLoop(void){return 1;}
static int padGetButtonsDown(int *p){(void)p;return 0;}
static void ui_transfer(const char *a,const char *b,curl_off_t c,curl_off_t d,double e,int f){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;}
'''
i=u.index('static unsigned next_char')
j=u.index('\nstatic ',i+1)
core=between(s,'static int parse_size','static int download_space')+between(s,'static int safe_name','static int html_name')+between(s,'static int html_type','static int html_prefix')+between(u,'enum { CAT_ALL','static const char *const cats')+between(u,'static const char *extension','static void ui_home')+u[i:j]+between(s,'enum { ENTRY_MAX','static int add_source(')+between(s,'static unsigned fold_char','static void remember_result')
post=r'''
int main(void){
 assert(curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK);
 filter();assert(shown==256 && results_limited);
 assert(strstr(catalog_status,"Primeros 256"));
 strcpy(query,"unico tardio");
 filter();assert(shown==1 && !strcmp(names[0],"Local999.nsp"));
 strcpy(query,"unico remoto");
 sync_catalogs();
 assert(index_count==2 && strstr(online_status,"2 de 3") && strstr(online_status,"1 MiB"));
 filter();assert(shown==1 && !strcmp(names[0],"Remoto1999.nup") && platform[0]==2 && expectations[0].has_size && expectations[0].size==7000000000ULL);
 cat=CAT_SWITCH;filter();assert(shown==0);
 cat=CAT_UPDATES;filter();assert(shown==1 && !strcmp(names[0],"Remoto1999.nup"));
 strcpy(query,"fuente final");
 cat=CAT_ALL;filter();assert(shown==1 && !strcmp(names[0],"Ultimo.nsp"));
 strcpy(query,"duplicado");filter();
 assert(shown==1&&expectations[0].has_hash&&expectations[0].size==20);
 strcpy(query,"conflicto");filter();assert(shown==1&&expectations[0].conflict);
 strcpy(query,"moonlight");filter();assert(shown==1);
 sync_catalogs();
 assert(index_count==2&&indexes[0].stale&&!indexes[1].stale);
 assert(strstr(online_status,"TSV inválido")&&strstr(online_status,"copia anterior"));
 strcpy(query,"unico remoto");filter();assert(shown==1&&!strcmp(names[0],"Remoto1999.nup"));
 for(int i=0;i<index_count;i++)free(indexes[i].body);
 curl_global_cleanup();
 puts("search regressions passed");
 return 0;
}
'''
hits=[]
class Handler(BaseHTTPRequestHandler):
 def log_message(self,*args): pass
 def do_GET(self):
  hits.append(self.path)
  if self.path=='/catalogo' and hits.count(self.path)>1:
   body=b'{"error":"unavailable"}'
  elif self.path=='/catalogo':
   body=(''.join(f'Remoto{i}.nup\thttp://localhost/{i}\tswitch2\tComún {i}\n' for i in range(1999))+'Remoto1999.nup\thttp://localhost/r\tswitch2\tÚnico remoto\t7000000000').encode()
  elif self.path=='/gigante':
   body=(b'a'*(1024*1024+16) if hits.count(self.path)==1 else b'{"error":"bad catalog"}')
  else:
   body=('Ultimo.nsp\thttp://localhost/z\tswitch1\tFuente final\n'
        +'Duplicado.nup\thttp://localhost/dup\tswitch2\tAlias alternativo\t20\t'+'a'*64+'\n'
        +'Conflicto.nup\thttp://localhost/conf\tswitch2\tConflicto\t8\n').encode()
  self.send_response(200)
  self.send_header('Content-Length', str(len(body)))
  self.end_headers()
  self.wfile.write(body)
with tempfile.TemporaryDirectory() as tmp:
 d=Path(tmp)
 p=d/'sdmc:'/'switch'/'NovaShop'
 p.mkdir(parents=True)
 (p/'catalog.tsv').write_text(''.join(f'Local{i}.nsp\thttp://localhost/{i}\tswitch1\tDemo\n' for i in range(999))+'Local999.nsp\thttp://localhost/p\tswitch1\tÚnico tardío\n'+'Duplicado.nup\thttp://localhost/dup\tswitch2\tDuplicado\nConflicto.nup\thttp://localhost/conf\tswitch2\tConflicto\t9\n')
 server=ThreadingHTTPServer(('127.0.0.1',0),Handler)
 thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
 (p/'servers.tsv').write_text(''.join(f'http://127.0.0.1:{server.server_port}{path}\n' for path in ('/catalogo','/gigante','/segunda')))
 (d/'test.c').write_text(pre+core+post)
 try:
  subprocess.run(['cc','-g','-Wall','-Wextra','-o',str(d/'test'),str(d/'test.c'),'-lcurl'],check=True)
  subprocess.run([str(d/'test')],cwd=d,check=True)
  assert hits==['/catalogo','/gigante','/segunda']*2,hits
 finally:
  server.shutdown()
