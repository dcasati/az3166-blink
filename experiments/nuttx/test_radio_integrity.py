"""Execute the actual boot verifier and prepared loader against faulted files."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent


class RadioIntegrity(unittest.TestCase):
    def test_precheck_and_uploaded_stream_integrity(self):
        source = os.environ.get("NUTTX_WEBPANEL_SOURCE")
        if not source:
            self.skipTest("Prepared WebPanel kernel source not supplied")
        source = Path(source)
        core = (source / "drivers/wireless/ieee80211/bcm43xxx/bcmf_core.c").read_text()
        start = core.index("int bcmf_upload_file(")
        end = core.index("\n#endif\n\nint bcmf_upload_nvram", start)
        function = core[start:end]
        self.assertIn("sha256final", function)
        payload = (b"approved-radio-image\0" * 20)
        digest = hashlib.sha256(payload).digest()
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            for folder in ("nuttx/fs", "crypto", "arch/board"):
                (work / folder).mkdir(parents=True)
            (work / "nuttx/config.h").write_text(
                '#define CONFIG_IEEE80211_BROADCOM_FWFILES 1\n'
                '#define CONFIG_EXAMPLES_WEBPANEL 1\n'
                '#define CONFIG_IEEE80211_BROADCOM_FWFILENAME "radio"\n'
                '#define FAR\n')
            (work / "crypto/sha2.h").write_bytes((source / "include/crypto/sha2.h").read_bytes())
            (work / "endian.h").write_text(
                '#include <stddef.h>\n'
                '#define LITTLE_ENDIAN 1234\n#define BIG_ENDIAN 4321\n'
                '#define BYTE_ORDER LITTLE_ENDIAN\n'
                '#define swap32 __builtin_bswap32\n#define swap64 __builtin_bswap64\n'
                'static inline void explicit_bzero(void *p,size_t n)'
                '{volatile unsigned char *b=p;while(n--)*b++=0;}\n')
            (work / "arch/board/radio_firmware.h").write_text(
                f'#define AZ3166_RADIO_BYTES {len(payload)}u\n'
                '#define AZ3166_RADIO_SHA256 {' +
                ','.join(str(b) for b in digest) + '}\n')
            (work / "nuttx/fs/fs.h").write_text(
                '#include <sys/types.h>\n#include <stdint.h>\n'
                'struct file { int unused; };\n'
                'int file_open(struct file *,const char *,int);\n'
                'ssize_t file_read(struct file *,void *,size_t);\n'
                'int file_close(struct file *);\n')
            harness = work / "harness.c"
            harness.write_text(
                '#include <nuttx/config.h>\n#include <nuttx/fs/fs.h>\n'
                '#include <stdint.h>\n#include <stdio.h>\n#include <stdlib.h>\n'
                '#include <errno.h>\n#include <fcntl.h>\n#include <string.h>\n'
                '#include <stdbool.h>\n#include <assert.h>\n#include <inttypes.h>\n'
                '#include <crypto/sha2.h>\n#include <arch/board/radio_firmware.h>\n'
                '#define BCMF_UPLOAD_TRANSFER_SIZE 64\n#define OK 0\n'
                '#define SBSDIO_SB_OFT_ADDR_MASK 0x7fff\n'
                '#define wlerr(...) ((void)0)\n#define wlinfo(...) ((void)0)\n'
                'typedef struct {int unused;} bcmf_interface_dev_t;\n'
                'static const uint8_t expected[]={' +
                ','.join(str(b) for b in payload) + '};\n'
                'static uint8_t data[sizeof(expected)+1], sent[sizeof(data)];\n'
                'static size_t position,length,uploaded;\nstatic int mode,closed;\n'
                'int file_open(struct file *f,const char *p,int flags)'
                '{position=0;return mode==4?-ENOENT:0;}\n'
                'ssize_t file_read(struct file *f,void *b,size_t n)'
                '{if(mode==5&&position>=14)return -EIO;'
                'if(n>7)n=7;if(n>length-position)n=length-position;'
                'memcpy(b,data+position,n);position+=n;return n;}\n'
                'int file_close(struct file *f){closed++;return mode==6?-EIO:0;}\n'
                'void *kmm_memalign(size_t a,size_t n){void *p=NULL;'
                'return posix_memalign(&p,a,n)?NULL:p;}\n'
                'void kmm_free(void *p){free(p);}\n'
                'int bcmf_core_set_backplane_window(bcmf_interface_dev_t *d,uint32_t a)'
                '{return 0;}\n'
                'int bcmf_transfer_bytes(bcmf_interface_dev_t *d,int w,int fn,'
                'uint32_t a,uint8_t *b,size_t n)'
                '{assert(((uintptr_t)b&15)==0);assert((n&3)==0);'
                'if(mode==7)return -EIO;assert(uploaded+n<=sizeof(sent));'
                'memcpy(sent+uploaded,b,n);uploaded+=n;return 0;}\n' +
                function +
                '\nint az3166_radio_verify(void);\n'
                'int main(int argc,char **argv){mode=atoi(argv[1]);'
                'memcpy(data,expected,sizeof(expected));length=sizeof(expected);'
                'if(mode==1)length--;if(mode==2)data[3]^=1;'
                'if(mode==3)length++;int a=az3166_radio_verify();'
                'position=0;closed=0;int b=bcmf_upload_file(NULL,0,"radio");'
                'if(mode==0){assert(a==0&&b==0);'
                'assert(uploaded==sizeof(expected));'
                'assert(!memcmp(sent,expected,sizeof(expected)));}'
                'else {if(mode!=7)assert(a<0);assert(b<0);}'
                'assert(closed==(mode==4?0:1));return 0;}\n')
            binary = work / "radio-test"
            result = subprocess.run(
                ["cc", "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-D_DARWIN_C_SOURCE",
                 "-DO_CLOEXEC=0", "-DFAR=", "-include", "stdint.h",
                 "-fsanitize=address,undefined", "-g", "-I", str(work),
                 str(harness), str(ROOT / "board/src/radio_verify.c"),
                 str(source / "crypto/sha2.c"), "-o", str(binary)],
                capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr.decode())
            for mode in range(8):
                result = subprocess.run([str(binary), str(mode)], capture_output=True)
                self.assertEqual(result.returncode, 0, f"mode={mode}: {result.stderr.decode()}")
