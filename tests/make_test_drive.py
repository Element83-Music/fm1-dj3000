# SPDX-License-Identifier: MPL-2.0
"""Test music, all of it made here in code, as a small rekordbox-style USB export in tests/out/stick, and
the same as a FAT32 drive image, tests/out/stick.img (own implementation; layout as documented by Deep Symmetry).
Needs numpy, scipy, pyfatfs and ffmpeg."""
import struct,os,shutil,subprocess,numpy as np
from scipy.signal import butter,sosfilt
OUT=os.path.join(os.path.dirname(os.path.abspath(__file__)),'out','stick'); PAGE=4096
# id,file,title,artist,key,bpm,first beat s, hot cues (bar), memory cues (bar)
TR=[(1,'01 Test Kick 140.mp3','Test Kick 140','Click Track','G',140.0,.2904,[1,17,33,81,101,153],[17,33,81,101,153]),
    (2,'02 Test Bass 140.mp3','Test Bass 140','Click Track','C#m',140.0,.0251,[1,9,17,49,65,81],[9,17,49,65,81]),
    (3,'03 Test Roller 143.mp3','Test Roller 143','Metro Nome','D#m',143.0,.0251,[1,17,49,67,97],[17,49,67,97]),
    (4,'04 Test Stepper 140.mp3','Test Stepper 140','Metro Nome','Fm',140.0,.0251,[1,9,25,41,49,65,73],[9,25,41,49,65,73])]
SECONDS={1:280,2:150,3:175,4:150}
PL=[(1,0,0,0,'FM1 Test',[1,2,3,4]),(2,0,1,0,'140 BPM only',[1,2,4]),(3,0,2,1,'Sets',[]),(4,3,0,0,'Late night',[3,2]),(5,3,1,1,'Openers',[]),(6,5,0,0,'Warm up',[4])]
SR=44100
def dec(f):                      # as the FM-1 decodes it: the encoder's delay kept
    return np.frombuffer(subprocess.run(['ffmpeg','-loglevel','error','-flags2','+skip_manual','-i',f,'-ac','2','-f','f32le','-'],capture_output=True,check=True).stdout,'<f4').reshape(-1,2)
def tone(t,mp3):                 # a made up track: a kick on the beat (higher on the bar's first), a hat off it, a bass
    n=SECONDS[t[0]]*SR;x=np.zeros(n+SR);b=60/t[5]*SR;o=round((t[6]-.0251)*SR);rng=np.random.default_rng(t[0])
    k=np.arange(int(.2*SR))/SR;h=rng.standard_normal(int(.04*SR))*np.exp(-np.arange(int(.04*SR))/SR*90)*.15
    kick=[np.sin(2*np.pi*(f*k+18*(1-np.exp(-k*30))/30*4))*np.exp(-k*16)*.7 for f in (62,50)];i=0
    while o+(i+.5)*b<n:
        p=int(round(o+i*b));x[p:p+len(k)]+=kick[i%4>0];q=int(p+b/2);x[q:q+len(h)]+=h
        if i//32%2:m=np.arange(int(b*.4))/SR;x[q:q+len(m)]+=.25*np.sin(2*np.pi*(55,65,49,73)[i//4%4]*m)*np.exp(-m*5)
        i+=1
    w=(np.clip(x[:n],-1,1)*30000).astype('<i2').tobytes()
    subprocess.run(['ffmpeg','-y','-loglevel','error','-f','s16le','-ar',str(SR),'-ac','1','-i','-','-ac','2','-c:a','libmp3lame','-b:a','128k',mp3],input=w,check=True)
def dstr(s):
    try:
        b=s.encode('ascii')
        if len(b)<=126:return bytes([((len(b)+1)<<1)|1])+b
        return b'\x40'+struct.pack('<H',len(b)+4)+b'\0'+b
    except UnicodeEncodeError:
        u=s.encode('utf-16-le');return b'\x90'+struct.pack('<H',len(u)+4)+b'\0'+u
def apath(i):return '/PIONEER/USBANLZ/P%03X/%08X/ANLZ0000.DAT'%(i,0x1A000+i)
def grid(t,dur):
    n=int((dur-t[6])*t[5]/60)+1;return [(i%4+1,round(t[5]*100),round((t[6]+i*60/t[5])*1000)) for i in range(n)]
def waves(x):
    m=x.mean(1);n=int(len(m)/SR*150);ed=(np.arange(n+1)*SR/150).astype(int);B=[]
    for lo,hi in((25,180),(180,2200),(2200,15000)):
        y=np.abs(sosfilt(butter(3,[lo,hi],'band',fs=SR,output='sos'),m));B.append(np.maximum.reduceat(y,np.minimum(ed[:-1],len(y)-1)))
    B=np.array(B)*np.array([[1.],[1.5],[2.6]]);pk=np.maximum.reduceat(np.abs(m),np.minimum(ed[:-1],len(m)-1));return B/np.percentile(B.max(0),99),np.minimum(1,pk/np.percentile(pk,99.5))
def sec(tag,hdr,body):return tag+struct.pack('>II',12+len(hdr),12+len(hdr)+len(body))+hdr+body
def pmai(ss):
    d=b''.join(ss);return b'PMAI'+struct.pack('>II',0x1C,0x1C+len(d))+struct.pack('>IIII',1,0x10000,0x10000,0)+d
def pcob(hot,ms):
    b=b''
    for k,t in enumerate(ms):
        e=bytearray(0x38);e[:4]=b'PCPT';struct.pack_into('>IIIIIHH',e,4,0x1C,0x38,k+1 if hot else 0,0 if hot else 4,0x10000,0xFFFF if k==0 else k-1,0xFFFF if k==len(ms)-1 else k+1)
        e[28]=1;struct.pack_into('>H',e,30,0x3E8);struct.pack_into('>II',e,32,t,0xFFFFFFFF);b+=bytes(e)
    return sec(b'PCOB',struct.pack('>IHHI',hot,0,len(ms),0xFFFFFFFF),b)
def pco2(hot,ms):
    b=b''
    for k,(t,le) in enumerate(ms):
        e=bytearray(0x58);e[:4]=b'PCP2';struct.pack_into('>III',e,4,0x10,0x58,k+1);e[16]=2 if le else 1;struct.pack_into('>II',e,20,t,le or 0xFFFFFFFF);b+=bytes(e)
    return sec(b'PCO2',struct.pack('>IHH',hot,len(ms),0),b)
def trow(t,aid,kid,dur,size):
    s=['']*21;s[10]='2026-12-24';s[14]=apath(t[0]);s[15]='2026-12-24';s[17]=t[2];s[19]=t[1];s[20]='/Contents/'+t[1]
    h=bytearray(0x5E+42);struct.pack_into('<HHI',h,0,0x24,(t[0]-1)*0x20,0xC0700)
    for o,v in((8,44100),(0x10,size),(0x20,kid),(0x30,160),(0x38,round(t[5]*100)),(0x44,aid),(0x48,t[0])):struct.pack_into('<I',h,o,v)
    struct.pack_into('<HHH',h,0x50,2026,16,0);struct.pack_into('<H',h,0x52,16);struct.pack_into('<H',h,0x54,int(dur));struct.pack_into('<HH',h,0x56,0x29,0);struct.pack_into('<HH',h,0x5A,1,3)
    b=b''
    for i,q in enumerate(s):struct.pack_into('<H',h,0x5E+2*i,len(h)+len(b));b+=dstr(q)
    return bytes(h)+b
def page(idx,typ,rows):
    p=bytearray(PAGE);n=len(rows);heap=0
    for k,r in enumerate(rows):
        p[0x28+heap:0x28+heap+len(r)]=r;g,j=divmod(k,16);b=PAGE-g*0x24;struct.pack_into('<H',p,b-6-2*j,heap);f=struct.unpack_from('<H',p,b-4)[0]|1<<j;struct.pack_into('<HH',p,b-4,f,f);heap+=(len(r)+3)&~3
    free=PAGE-0x28-heap-((n+15)//16)*0x24;assert free>=0
    struct.pack_into('<IIIIII',p,0,0,idx,typ,0x3FFFFFF,1,0);p[0x18]=n;p[0x19]=(n*0x20)&0xFF;p[0x1A]=n*0x20>>8;p[0x1B]=0x34 if typ==0 else 0x24
    struct.pack_into('<HHHHHH',p,0x1C,free,heap,1,0x1FFF if n==0 else n-1,0,0);return bytes(p)
shutil.rmtree(OUT,ignore_errors=True);os.makedirs(OUT+'/Contents');os.makedirs(OUT+'/PIONEER/rekordbox')
arts=sorted({t[3] for t in TR});keys=sorted({t[4] for t in TR});rows={0:[],2:[],5:[],7:[],8:[]}
for t in TR:
    src=OUT+'/Contents/'+t[1];tone(t,src);x=dec(src);dur=len(x)/SR;g=grid(t,dur);bar=lambda b:g[(b-1)*4][2]
    B,h=waves(x);n=len(h);col=np.clip((B/np.maximum(B.max(0),1e-6))**1.3*7,0,7).round().astype(int);ht=(h**.8*31).round().astype(int);w5=((col[0]<<13)|(col[1]<<10)|(col[2]<<7)|(ht<<2)).astype('>u2').tobytes()
    wh=np.clip(B[2]*7,0,7).astype(int);w3=((wh<<5)|ht).astype(np.uint8).tobytes()
    e=np.linspace(0,n,401).astype(int);pr=np.array([np.sort(ht[a:b])[-max(1,(b-a)//4):].mean() for a,b in zip(e,e[1:])]).round().astype(int);pw=((np.array([wh[a:b].mean() for a,b in zip(e,e[1:])]).astype(int)<<5)|pr).astype(np.uint8).tobytes()
    pth=('/Contents/'+t[1]).encode('utf-16-be')+b'\0\0';ppth=sec(b'PPTH',struct.pack('>I',len(pth)),pth)
    q=b''.join(struct.pack('>HHI',*v) for v in g)
    dat=pmai([ppth,sec(b'PQTZ',struct.pack('>III',0,0x80000,len(g)),q),sec(b'PWAV',struct.pack('>II',400,0x10000),pw),pcob(1,[bar(b) for b in t[7]][:3]),pcob(0,[bar(b) for b in t[8]])])
    ext=pmai([ppth,sec(b'PWV3',struct.pack('>III',1,n,0x960000),w3),sec(b'PWV5',struct.pack('>III',2,n,0x960305),w5),pco2(1,[(bar(b),0) for b in ((t[7]+[21,25])[:7])]+[(bar(5),bar(6))])])
    p=OUT+apath(t[0]);os.makedirs(os.path.dirname(p));open(p,'wb').write(dat);open(p[:-3]+'EXT','wb').write(ext)
    rows[0].append(trow(t,arts.index(t[3])+1,keys.index(t[4])+1,dur,os.path.getsize(src)))
    print(t[2],round(dur,1),'s',len(g),'beats','cues',[(b,round(bar(b)/1000,2)) for b in t[7]])
rows[2]=[struct.pack('<HHIBB',0x60,i*0x20,i+1,3,10)+dstr(a) for i,a in enumerate(arts)]
rows[5]=[struct.pack('<II',i+1,i+1)+dstr(k) for i,k in enumerate(keys)]
rows[7]=[struct.pack('<IIIII',p[1],0,p[2],p[0],p[3])+dstr(p[4]) for p in PL]
rows[8]=[struct.pack('<III',i+1,k,p[0]) for p in PL for i,k in enumerate(p[5])]
types=sorted(rows);h=bytearray(PAGE);struct.pack_into('<IIIIII',h,0,0,PAGE,len(types),len(types)+1,5,1)
for i,ty in enumerate(types):struct.pack_into('<IIII',h,28+16*i,ty,0x3FFFFFF,i+1,i+1)
open(OUT+'/PIONEER/rekordbox/export.pdb','wb').write(bytes(h)+b''.join(page(i+1,ty,rows[ty]) for i,ty in enumerate(types)))
from pyfatfs.PyFat import PyFat
from pyfatfs.PyFatFS import PyFatFS
img=OUT+'.img';mb=64
open(img,'wb').truncate(mb<<20)
p=PyFat();p.mkfs(img,fat_type=PyFat.FAT_TYPE_FAT32,size=mb<<20,sector_size=512,label='JAMTEST');p.close()
fs=PyFatFS(img)
for d,_,ff in os.walk(OUT):
    if d!=OUT:fs.makedirs(d[len(OUT):],recreate=True)
    for f in ff:fs.writebytes(d[len(OUT):]+'/'+f,open(d+'/'+f,'rb').read())
fs.close()
