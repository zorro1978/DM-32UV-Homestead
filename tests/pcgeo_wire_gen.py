from pathlib import Path
import sys
root=Path(__file__).resolve().parents[1]
port=(root/'src/port.c').read_text()
test=(root/'tests/pcgeo_wire_test.c').read_text()
reply=port[port.index('static uint8_t pc_reply_buf'):port.index('static void reboot(void)')]
parser=port[port.index('static void pc_byte(int c)'):port.index('void port_poll(void)')]
assert 'if (pg_dispatch(cmd,p,n)) return;' in port
test=test.replace('store[8192],pc_reply_buf[1040],response[1040]','store[8192],response[1040]')
start=test.index('static void reply(')
end=test.index('#include "pcgeo_usb.inc"',start)
test=test[:start]+'''
static int fr_n,fr_len;static uint8_t fr[1100];static unsigned pc_ok,pc_bad;static uint8_t outcmd;
static void drop_echo(void){fr_n=0;}
static void port_write(const uint8_t *p,int n){
 assert(n>=6&&p[0]==0xab&&p[1]==0xcd&&(p[2]&128)&&n==(p[3]|p[4]<<8)+6);
 uint8_t c=0;for(int i=2;i<n-1;i++)c+=p[i];assert(c==p[n-1]);rn=n-6;outcmd=p[2]&127;memcpy(response,p+5,rn);
}
'''+reply+test[end:]
start=test.index('int main(void)')
helpers='''
static void pc_frame(uint8_t cmd,const uint8_t*p,int n){assert(pg_dispatch(cmd,p,n));}
'''+parser+'''
static int wire(uint8_t c,const uint8_t*p,int n){
 uint8_t f[1100]={0xab,0xcd,c,(uint8_t)n,(uint8_t)(n>>8)};
 if(n)memcpy(f+5,p,n);uint8_t sum=0;for(int i=2;i<n+5;i++)sum+=f[i];f[n+5]=sum;
 unsigned old=pc_ok;rn=-1;
 for(int i=0;i<n+6;i++){pc_byte(f[i]);if(i<n+5)assert(rn==-1);}
 return rn>=0&&outcmd==c&&pc_ok==old+1;
}
'''
test=test[:start]+helpers+test[start:].replace('pg_dispatch(', 'wire(')
test=test.replace('puts("Exact firmware USB handler', '''unsigned before=pc_bad;int old=wr;rn=-1;
 uint8_t badframe[6]={0xab,0xcd,'q',0,0,0};for(int i=0;i<6;i++)pc_byte(badframe[i]);
 assert(pc_bad==before+1&&wr==old&&rn==-1);
 puts("Exact firmware outer frame parser/reply encoder and USB handler''')
Path(sys.argv[1]).write_text(test)
