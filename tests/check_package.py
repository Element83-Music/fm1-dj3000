# SPDX-License-Identifier: MPL-2.0
# Checks a .fwsc package: its checksums, its identity, its name.   tests/check_package.py FILE...
import struct,re,sys
def crc(b,c=0):
    for x in b:
        c^=x<<8
        for _ in range(8):c=((c<<1)^0x1021)&0xFFFF if c&0x8000 else (c<<1)&0xFFFF
    return c
def enc(b,k=0xFFFF):
    o=bytearray(b)
    for i in range(len(o)):o[i]^=k&255;k=((k<<1)^(0x1021 if k&0x8000 else 0))&0xFFFF
    return bytes(o)
for f in sys.argv[1:]:
    raw=open(f,'rb').read();L=b''.join(raw[i*0x30:i*0x30+0x2F] for i in range(20))+raw[960:]
    ident=''.join(chr((raw[i*0x30+0x2F]-i-1)&255) for i in range(20) if raw[i*0x30+0x2F]!=0x7D)
    h=enc(L[:64]);tot,n=struct.unpack_from('<IH',h,4);print(f.split('/')[-1],'| identity',ident,'| header CRC',crc(h[2:64])==struct.unpack_from('<H',h)[0],'| list CRC',crc(L[64:64+80*n])==struct.unpack_from('<H',h,2)[0],'| size',tot==len(L))
    for k in range(n):
        e=enc(L[64+80*k:144+80*k]);t,ix,c,_,off,ln,pad=struct.unpack_from('<HHHHIII',e);nm=e[64:].split(b'\0')[0].decode();d=L[off:off+ln];print('  ',nm,ln,'CRC',crc(d)==c)
        if nm=='flash.bin':
            r=d[0x4000:0x4000+0x9C000]
            def sfc(b,key):return b''.join(enc(b[i:i+32],key^(i>>2)) for i in range(0,len(b),32))
            a=sfc(r,0x980F);dc,o,s=struct.unpack_from('<HII',a,2);print('   app area CRC (with your FM-1s chip key)',crc(a[32:s])==dc,sorted(set(re.findall(rb'FM1-DJ3000',a))))
