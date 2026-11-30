"""Native NSH script EOF and readline error propagation regressions."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest


class NativeScriptTests(unittest.TestCase):
    def apps(self):
        path = os.environ.get("NUTTX_SCRIPT_SOURCE")
        if path:
            return Path(path)
        path = os.environ.get("NUTTX_SOURCE_TESTS")
        if not path:
            self.skipTest("Prepared native apps source required")
        return Path(path).parent / "apps"

    def compile_run(self, code):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "test.c"
            source.write_text(code)
            binary = root / "test"
            subprocess.run([
                os.environ.get("CC", "cc"), "-std=c11", "-D_DEFAULT_SOURCE",
                "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                str(source), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_script_eof_and_command_failures(self):
        source = (self.apps() / "nshlib/nsh_script.c").read_text()
        start = source.index("int nsh_script(")
        function = source[start:source.index("\n/****************************************************************************", start)]
        self.compile_run(r"""
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define FAR
#define OK 0
#define ERROR -1
#define LINE_MAX 128
#define CONFIG_NSH_DISABLE_LOOPS 1
#define NSH_PFLAG_SILENT 1
#define NSH_PFLAG_IGNORE 2
#define NSH_ERRNO errno
struct nsh_vtbl_s {struct {int np_fd; unsigned int np_flags;} np;};
static int mode, calls, parsed, errors;
static char line[128];
static const char *g_fmtcmdfailed = "failed";
static char *nsh_getfullpath(struct nsh_vtbl_s *v, const char *p)
{(void)v; return strdup(p);}
static void nsh_freefullpath(char *p) {free(p);}
static char *nsh_linebuffer(struct nsh_vtbl_s *v) {(void)v; return line;}
static void nsh_error(struct nsh_vtbl_s *v,const char *f,const char *c,
                      const char *op,int e)
{(void)v;(void)f;(void)c;(void)op;assert(e);errors++;}
static void nsh_output(struct nsh_vtbl_s *v,const char *f,const char *s)
{(void)v;(void)f;(void)s;}
static int nsh_parse(struct nsh_vtbl_s *v,char *s)
{(void)v;assert(*s);parsed++;return mode==3?-1:0;}
static int readline_fd(char *s,int n,int fd,int out)
{
  assert(n==128&&fd>=0&&out==-1);
  if(mode==1){errno=EIO;return -EIO;}
  if(mode==2){errno=EPERM;return EOF;}
  if(mode==4||calls++){errno=0;return EOF;}
  strcpy(s,mode==5?"echo ok":"echo ok\n");errno=0;return strlen(s);
}
""" + function + r"""
int main(void)
{
  char path[]="/tmp/nsh-script-test-XXXXXX";
  int fd=mkstemp(path);assert(fd>=0&&close(fd)==0);
  for(mode=0;mode<6;mode++)
    {
      struct nsh_vtbl_s v={.np={.np_fd=19,.np_flags=NSH_PFLAG_SILENT}};
      calls=parsed=errors=0;
      int ret=nsh_script(&v,"sh",path,true);
      assert(v.np.np_fd==19);
      if(mode==1||mode==2){assert(ret<0&&parsed==0&&errors==1);}
      else if(mode==3){assert(ret<0&&parsed==1);}
      else{assert(ret==0&&parsed==(mode==4?0:1));}
    }
  assert(unlink(path)==0);
  puts("Native script EOF, empty/final-line and command/read failure tests passed");
  return 0;
}
""")

    def test_readline_eof_and_partial_io_error(self):
        source = (self.apps() / "system/readline/readline_fd.c").read_text()
        start = source.index("struct readline_s\n")
        structure = source[start:source.index("\n};", start) + 3]
        start = source.index("static int readline_getc(")
        getc = source[start:source.index("\n/****************************************************************************", start)]
        functions = source[source.index("ssize_t readline_fd("):]
        self.compile_run(r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>
#define FAR
#define UNUSED(x) (void)(x)
#define DEBUGASSERT assert
#define READLINE_RETURN_ON_EINTR 1
struct rl_common_s {int (*rl_getc)(struct rl_common_s *);};
static int fault, reads;
static ssize_t test_read(int fd,void *b,size_t n)
{
  reads++;
  if(fault==1&&reads==1){errno=EINTR;return -1;}
  if(fault==2&&reads==4){errno=EIO;return -1;}
  if(fault==3){errno=EPERM;return -1;}
  return read(fd,b,n);
}
static ssize_t readline_common(struct rl_common_s *v,char *b,int n,
                               unsigned int options)
{
  (void)options;int used=0;
  while(used<n-1)
    {
      int ch=v->rl_getc(v);
      if(ch==EOF){b[used]=0;return used?used:EOF;}
      b[used++]=ch;
      if(ch=='\n')break;
    }
  b[used]=0;return used;
}
ssize_t readline_fd_ex(char *,int,int,int,unsigned int);
#define read test_read
""" + structure + "\n" + getc + "\n" + functions + r"""
#undef read
int main(void)
{
  char path[]="/tmp/nsh-readline-test-XXXXXX",buf[128];
  int fd=mkstemp(path);assert(fd>=0);
  errno=ENOTTY;
  assert(readline_fd(buf,sizeof(buf),fd,-1)==EOF&&errno==0);
  fault=1;reads=0;
  assert(readline_fd(buf,sizeof(buf),fd,-1)==EOF&&errno==0);
  fault=1;reads=0;
  assert(readline_fd_ex(buf,sizeof(buf),fd,-1,READLINE_RETURN_ON_EINTR)==-EINTR);
  assert(errno==EINTR);
  fault=3;reads=0;
  assert(readline_fd(buf,sizeof(buf),fd,-1)==-EPERM&&errno==EPERM);
  fault=0;assert(write(fd,"echo ok\n",8)==8&&lseek(fd,0,SEEK_SET)==0);
  fault=2;reads=0;
  assert(readline_fd(buf,sizeof(buf),fd,-1)==-EIO&&errno==EIO);
  fault=0;assert(lseek(fd,0,SEEK_SET)==0);
  assert(readline_fd(buf,sizeof(buf),fd,-1)==8&&!strcmp(buf,"echo ok\n"));
  assert(readline_fd(buf,sizeof(buf),fd,-1)==EOF&&errno==0);
  assert(close(fd)==0&&unlink(path)==0);
  assert(readline_fd(buf,sizeof(buf),-1,-1)==-EBADF&&errno==EBADF);
  puts("Native readline EOF, EINTR and partial/fatal I/O propagation passed");
  return 0;
}
""")
