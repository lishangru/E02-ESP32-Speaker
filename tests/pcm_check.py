from pathlib import Path
import subprocess
s=Path('../speaker/main/audio_output.c').read_text('utf8')
a=s.index('static union {',s.index('The audio task consumes'))
b=s.index('static const uint8_t s_silence',a)
c=s.index('// Expand backwards')
d=s.index('pcm = s_fm_i2s;',c)
src='#include <stdint.h>\n#include <assert.h>\n#include <string.h>\n#include <stdio.h>\n#define SPEAKER_PCM_BLOCK_BYTES 1024\n'+s[a:b]+'''
#define s_fm_i2s stage.wide
int main(void) {
 int16_t ref[1024];
 for(int ext=0;ext<2;ext++)for(size_t samples=1;samples<=1024;samples++){
  for(size_t i=0;i<samples;i++)s_mono_stereo[i]=ref[i]=(int16_t)(i*277+samples*4127);
  const void* pcm=ext?ref:s_mono_stereo;
'''+s[c:d]+'''
  for(size_t i=0;i<samples;i++)assert(s_fm_i2s[i]==(int32_t)ref[i]*65536);
 }
 puts("PASS 2048 audio buffer expansion cases");
}
'''
Path('pcm_check.c').write_text(src,'utf8')
subprocess.run(['gcc','-O2','-Wall','-Werror','pcm_check.c','-o','pcm_check.exe'],check=True)
subprocess.run(['./pcm_check.exe'],check=True)
