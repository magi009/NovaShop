"""Exercise the production C downloader with libcurl and a localhost server (Linux).
Run: python3 tests/resume_host.py. Needs cc, libcurl/OpenSSL development headers.
"""
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import socket
import subprocess
import tempfile
import threading
import time

repo = Path(__file__).resolve().parents[1]
source = (repo / "source/main.c").read_text()
c = source[:source.index("static char last_status")]
c = c.replace("#include <switch.h>", r'''
#include <openssl/sha.h>
typedef SHA256_CTX Sha256Context;
#define sha256ContextCreate SHA256_Init
#define sha256ContextUpdate SHA256_Update
static void sha256ContextGetHash(Sha256Context *ctx, unsigned char *out){SHA256_Final(out,ctx);}
typedef int PadState;
enum { HidNpadButton_B=1 };
static int pause_for_test;
''')
c = c.replace('#include "ui.h"',r'''
#include <stdarg.h>
#include <assert.h>
static char ui_destination[120],ui_message[256];
static curl_off_t test_now;
static void padUpdate(PadState *p){(void)p;}
static int appletMainLoop(void){return 1;}
static int padGetButtonsDown(PadState *p){(void)p;return pause_for_test&&test_now>=64*1024;}
static void ui_transfer(const char *a,const char *b,curl_off_t n,curl_off_t t,double r,int f){
    (void)a;(void)b;(void)t;(void)r;(void)f;(void)n;
}
static void ui_note(const char *fmt,...){
    va_list va; va_start(va,fmt);vsnprintf(ui_message,sizeof ui_message,fmt,va);va_end(va);
}
''')
c = c.replace("    padUpdate(&pad);\n    if (!appletMainLoop()", "    test_now=now;\n    padUpdate(&pad);\n    if (!appletMainLoop()",1)
a,b=c.index("static int keyboard"),c.index('#include "resume.h"')
c=c[:a]+c[b:]
c+=r'''
int main(int argc,char **argv){
    assert(argc==5&&curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK);
    DownloadExpected expected={0};
    if(strlen(argv[3])==64){assert(parse_hash(argv[3],expected.sha));expected.has_hash=1;}
    active_platform=2;
    if(!strcmp(argv[4],"sparse")){
        Partial p={0};
        partial_paths(&p,platform_path[2],argv[1],argv[2],&expected);
        int f=open(p.part,O_WRONLY|O_CREAT|O_EXCL,0600);
        assert(f>=0&&ftruncate(f,UINT64_C(4294967312))==0&&close(f)==0);
        FILE *meta=fopen(p.meta,"w");
        assert(meta&&fprintf(meta,"\"v1\"\n%s\n",argv[1])>0&&fclose(meta)==0);
    }
    pause_for_test=!strcmp(argv[4],"pause");
    download(argv[1],argv[2],&expected);
    puts(ui_message);
    curl_global_cleanup();
    return last_success?0:3;
}
'''
payload=bytes(range(256))*1024
digest=hashlib.sha256(payload).hexdigest()
hits={}
kill_ready=threading.Event()
kill_release=threading.Event()
class Handler(BaseHTTPRequestHandler):
    def log_message(self,*args): pass
    def do_GET(self):
        path=self.path
        rang,validator=self.headers.get("Range"),self.headers.get("If-Range")
        calls=hits.setdefault(path,[])
        calls.append((rang,validator))
        code,body,etag,range_header=200,payload,'"v1"',None
        if path in ("/hash","/none","/bad-hash"):
            etag=None
        if path in ("/unknown","/ignore"):
            etag='"v1"'
        expected_length=len(payload)
        if rang and path=="/temporary-503" and len(calls)==2:
            self.send_error(503)
            return
        if rang and path!="/ignore":
            offset=int(rang.removeprefix("bytes=").removesuffix("-"))
            start=offset+int(path=="/wrong-range")
            if path=="/sparse":
                expected_length=4294967312+32
                body=b'Z'*32
            else:
                body=payload[start:]
                if path=="/bad-hash":
                    body=b'X'+body[1:]
            code=206
            range_header=f"bytes {start}-{expected_length-1}/{expected_length}"
            if path=="/changed":
                etag='"v2"'
        first=len(calls)==1 and path not in ("/sparse","/manual")
        self.send_response(code)
        self.send_header("Content-Type","application/octet-stream")
        if etag: self.send_header("ETag",etag)
        if range_header: self.send_header("Content-Range",range_header)
        if path!="/unknown" or not first: self.send_header("Content-Length",str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body[:131072] if first else body)
        except (BrokenPipeError, ConnectionResetError):
            pass
        if first and path=="/force-close":
            kill_ready.set()
            kill_release.wait(10)
        if first:
            try: self.connection.shutdown(socket.SHUT_WR)
            except OSError: pass

with tempfile.TemporaryDirectory() as work:
    d=Path(work)
    dest=d/"sdmc:"/"switchrom"/"Switch 2"
    dest.mkdir(parents=True)
    (d/"host.c").write_text(c)
    subprocess.run(["cc","-std=gnu11","-D_FILE_OFFSET_BITS=64","-Werror","-Wno-deprecated-declarations",
                    "-I",str(repo/"source"),"host.c","-lcurl","-lcrypto","-o","host"],cwd=d,check=True)
    server=ThreadingHTTPServer(("127.0.0.1",0),Handler)
    threading.Thread(target=server.serve_forever,daemon=True).start()
    def run(path, hash_value="-", arg="-"):
        return subprocess.run(["./host",f"http://127.0.0.1:{server.server_port}/{path}",
                               f"{path}.nsp",hash_value,arg],cwd=d,text=True,capture_output=True,timeout=10)
    for path in ("etag","hash","none","ignore","wrong-range","changed","bad-hash","manual"):
        h=digest if path in ("hash","bad-hash") else "-"
        out=run(path,h,"pause" if path=="manual" else "-")
        assert out.returncode==3 and not (dest/f"{path}.nsp").exists(),(path,out)
        assert bool(list(dest.glob("*.part")))==(path!="none"),(path,out)
        out=run(path,h)
        if path=="bad-hash":
            assert out.returncode==3 and "SHA-256" in out.stdout and not (dest/f"{path}.nsp").exists(),out
        else:
            assert out.returncode==0 and (dest/f"{path}.nsp").read_bytes()==payload,(path,out)
        assert not list(dest.glob("*.part"))
        if path in ("etag","hash","manual","wrong-range","changed","ignore","bad-hash"):
            assert hits["/"+path][1][0].startswith("bytes="),hits
            assert hits["/"+path][1][1]==(None if h==digest else '"v1"'),hits
        if path in ("ignore","wrong-range","changed"):
            assert hits["/"+path][2]==(None,None),hits
        if path=="none":
            assert hits["/"+path]==[(None,None),(None,None)],hits
    assert run("temporary-503").returncode==3
    part,=dest.glob("*.part")
    original_bytes=part.read_bytes()
    failure=run("temporary-503")
    assert failure.returncode==3 and part.read_bytes()==original_bytes,failure
    assert run("temporary-503").returncode==0
    assert (dest/"temporary-503.nsp").read_bytes()==payload
    forced=subprocess.Popen(["./host",f"http://127.0.0.1:{server.server_port}/force-close",
                             "force-close.nsp","-","-"],cwd=d)
    try:
        assert kill_ready.wait(5)
        deadline=time.monotonic()+5
        while time.monotonic()<deadline:
            stored=list(dest.glob("*.part"))
            if stored and stored[0].stat().st_size>=65536:
                break
            time.sleep(.02)
        else: raise AssertionError("partial not persisted before cancellation")
        assert list(dest.glob("*.meta"))
    finally:
        forced.kill()
        forced.wait(5)
        kill_release.set()
    assert run("force-close").returncode==0
    assert hits["/force-close"][1][0].startswith("bytes=")
    assert (dest/"force-close.nsp").read_bytes()==payload
    out=run("sparse",arg="sparse")
    assert out.returncode==0 and hits["/sparse"]==[("bytes=4294967312-",'"v1"')],out
    assert (dest/"sparse.nsp").stat().st_size==4294967344
    with (dest/"sparse.nsp").open("rb") as fp:
        fp.seek(4294967312)
        assert fp.read()==b'Z'*32
    server.shutdown()
    print("Resume: ETag, SHA-256, B pause, restart on 200/bad range/changed ETag, no validator, hash rejection, forced process exit, HTTP 503 retention, and offsets above 4 GiB passed.")
