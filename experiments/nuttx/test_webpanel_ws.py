"""Exercise production PTY partial-I/O and cooperative-close logic."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent


class WebPanelTerminal(unittest.TestCase):
    def test_partial_interrupt_busy_errors_and_owned_close(self):
        source = (ROOT / "webpanel/ws_terminal.c").read_text()
        structure = source[source.index("struct ws_session\n"):
                           source.index("\nstatic int g_ready;")]
        flush = source[source.index("static int flush_input("):
                       source.index("\nstatic int callback(")]
        closed = source.split("case LWS_CALLBACK_CLOSED:", 1)[1].split("    default:", 1)[0]
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            harness = work / "ws.c"
            harness.write_text(
                '#include <sys/types.h>\n#include <stdio.h>\n#include <errno.h>\n'
                '#include <string.h>\n#include <assert.h>\n'
                '#define IO_SIZE 512\n#define LWS_PRE 16\n' + structure +
                '\nstatic int mode,calls,close_calls,g_client=1;static pid_t g_reap;'
                'static char sent[32];static size_t written;\n'
                'static ssize_t fake_write(int fd,const void *p,size_t n)'
                '{int count=calls++;if(mode==1&&count==1){errno=EAGAIN;return -1;}'
                'if(mode==2&&count==0){errno=EINTR;return -1;}'
                'if(mode==3)return 0;if(mode==4){errno=EIO;return -1;}'
                'if(mode==5){errno=EAGAIN;return -1;}'
                'if(n>2)n=2;memcpy(sent+written,p,n);written+=n;return n;}\n'
                '#define write fake_write\n' + flush +
                '\nstatic int fake_close(int fd){close_calls++;return mode==4?-1:0;}\n'
                '#define close fake_close\n'
                'static void close_session(struct ws_session *session){switch(0){case 0:' +
                closed + 'default:break;}}\n'
                'int main(void){struct ws_session s={.master=4,.child=73,.owned=1};'
                'memcpy(s.rx,"helloworld",10);s.pending=10;mode=1;'
                'assert(!flush_input(&s));assert(s.pending==8);'
                'assert(!memcmp(s.rx,"lloworld",8));mode=2;calls=0;'
                'assert(!flush_input(&s));assert(s.pending==0);'
                'assert(written==10&&!memcmp(sent,"helloworld",10));'
                's.pending=2;mode=3;assert(flush_input(&s)<0&&s.pending==2);'
                'mode=4;assert(flush_input(&s)<0&&s.pending==2);'
                'mode=5;assert(!flush_input(&s)&&s.pending==2);'
                'struct ws_session unowned={0};close_session(&unowned);'
                'assert(close_calls==0);mode=0;close_session(&s);'
                'assert(close_calls==1&&s.master==-1&&g_reap==73&&g_client==1);'
                's.owned=1;s.master=4;mode=4;close_session(&s);'
                'assert(g_reap==-1&&g_client==1);return 0;}\n')
            binary = work / "test"
            result = subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Wno-unused-parameter",
                 "-fsanitize=address,undefined", str(harness), "-o", str(binary)],
                capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr.decode())
            result = subprocess.run([str(binary)], capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr.decode())
