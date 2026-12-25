import math, random
from PIL import Image, ImageDraw
random.seed(3)
cols=[(205,150,115),(205,150,115),(62,82,48),(52,56,66),(40,42,36),(45,30,20),(70,74,80),(125,75,35),(48,30,18)]
tex=Image.new('RGB',(128,128))
for c,col in enumerate(cols):
    for y in range(32):
        for x in range(32):
            n=random.randint(-7,7)
            k=col
            if c==2 and math.sin(x*.5+y*.23)+math.sin(y*.6-x*.31)>.8: k=(90,96,58)
            if c==7: n+=int(14*math.sin(y*1.3+x*.15))
            if c==6 and x in(8,9): n+=45
            tex.putpixel((c%4*32+x,c//4*32+y),tuple(max(0,min(255,v+n)) for v in k))
d=ImageDraw.Draw(tex)
def R(x0,y0,x1,y1,c): d.rectangle([32+x0,y0,32+x1,y1],fill=c)
R(0,0,31,5,cols[8])
for ex in(12,18):
    R(ex-1,12,ex+2,12,(60,38,22)); R(ex,14,ex+1,15,(235,235,230)); R(ex+(ex<16),14,ex+(ex<16),15,(35,50,70))
R(15,16,16,20,(178,122,92)); R(13,24,18,24,(140,70,65))
for x,y in((36,66),(44,66)): d.rectangle([x-32,y,x-27,y+8],outline=(75,78,62))
tex.save('skin.png')

tris=[]  # (parte, [(pos,uv)x3])
def uv(c,u,v): return ((c%4*32+1+u*30), (c//4*32+1+v*30))
def add(part,a,b,c): tris.append((part,[a,b,c]))
def quad(part,a,b,c,d): add(part,a,b,c); add(part,a,c,d)
def sub(a,b): return [a[i]-b[i] for i in range(3)]
def cross(a,b): return [a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]]
def norm(a):
    l=math.sqrt(sum(x*x for x in a)) or 1; return [x/l for x in a]
def lathe(part,rings,cell,N=10):
    # rings: (centro, radio_x, radio_z)
    axis=norm(sub(rings[-1][0],rings[0][0]))
    ref=[0,0,1] if abs(axis[2])<.9 else [0,1,0]
    f=norm([ref[i]-axis[i]*sum(ref[j]*axis[j] for j in range(3)) for i in range(3)])
    s=norm(cross(axis,f))
    if abs(axis[1])>.9: s=[1,0,0]; f=[0,0,1]
    P=[]
    for j,(c,rx,rz) in enumerate(rings):
        row=[]
        for k in range(N+1):
            a=2*math.pi*k/N-math.pi
            p=[c[i]+s[i]*math.sin(a)*rx+f[i]*math.cos(a)*rz for i in range(3)]
            row.append((p,uv(cell,k/N,1-j/(len(rings)-1))))
        P.append(row)
    for j in range(len(rings)-1):
        for k in range(N): quad(part,P[j][k],P[j][k+1],P[j+1][k+1],P[j+1][k])
    for j in (0,len(rings)-1):
        c,rx,rz=rings[j]
        if rx>.001:
            for k in range(N): add(part,(list(c),uv(cell,.5,.5)),P[j][k],P[j][k+1])
def tube(part,a,b,r0,r1,cell,N=8): lathe(part,[(a,r0,r0),(b,r1,r1)],cell,N)
def V(y,x=0,z=0): return [x,y,z]
# torso (0)
lathe(0,[(V(.92),.17,.12),(V(1.05),.15,.11),(V(1.25),.19,.13),(V(1.42),.23,.13),(V(1.52),.13,.09)],2,12)
lathe(0,[(V(1.07),.175,.135),(V(1.25),.205,.150),(V(1.40),.215,.145)],4,12)
lathe(0,[(V(.94),.178,.128),(V(1.00),.170,.125)],5,12)
tube(0,V(1.50),V(1.58),.06,.055,0)
def head(rows,cell): lathe(0,[(V(y),rx,rz) for y,rx,rz in rows],cell,12)
head([(1.55,.035,.045),(1.59,.080,.090),(1.65,.102,.110),(1.71,.105,.115),(1.76,.095,.105)],1)
head([(1.74,.108,.118),(1.79,.092,.102),(1.83,.045,.050),(1.84,.0,.0)],8)
# piernas (1 izq, 2 der)
for part,x in ((1,-.095),(2,.095)):
    tube(part,V(.96,x),V(.52,x),.095,.068,3,10)
    tube(part,V(.54,x),V(.12,x),.072,.052,3,10)
    lathe(part,[(V(0,x,.04),.065,.13),(V(.08,x,.03),.064,.11),(V(.19,x),.060,.065)],5,10)
# brazos (3)
for sh,el,ha in (([.24,1.43,0],[.33,1.17,-.02],[.19,1.14,.22]),([-.24,1.43,0],[-.22,1.18,.22],[.12,1.17,.55])):
    tube(3,sh,el,.072,.050,2); tube(3,el,ha,.052,.034,0)
    tube(3,ha,[ha[0],ha[1],ha[2]+.08],.038,.030,5)
# escopeta (4) y corredera (5)
G=.16
tube(4,[G,1.22,.40],[G,1.22,1.05],.022,.022,6,10)
tube(4,[G,1.175,.40],[G,1.175,.92],.019,.019,6,10)
tube(4,[G,1.20,1.03],[G,1.20,1.05],.045,.045,6,8)
lathe(4,[([G,1.20,.18],.030,.055),([G,1.20,.42],.030,.050)],6,8)
lathe(4,[([G,1.13,-.10],.028,.075),([G,1.17,.06],.022,.045),([G,1.19,.19],.026,.040)],7,8)
tube(4,[G,1.16,.23],[G,1.08,.18],.022,.018,7)
tube(5,[G,1.175,.48],[G,1.175,.66],.036,.036,7,10)

with open('jugador.obj','w') as f:
    f.write('mtllib jugador.mtl\nusemtl skin\n'); n=0
    for part,t in tris:
        for p,(u,v) in t: f.write('v %.4f %.4f %.4f\nvt %.4f %.4f\n'%(*p,u/128,1-v/128))
        f.write('f %d/%d %d/%d %d/%d\n'%(n+1,n+1,n+2,n+2,n+3,n+3)); n+=3
open('jugador.mtl','w').write('newmtl skin\nmap_Kd skin.png\n')
with open('model.h','w') as f:
    f.write('typedef struct { short part; float p[3][3], uv[3][2], n[3]; } Tri;\n')
    f.write('#define NTRIS %d\nstatic const Tri model[NTRIS] = {\n'%len(tris))
    g=lambda s:','.join('%.3ff'%x for x in s)
    for part,t in tris:
        nn=norm(cross(sub(t[1][0],t[0][0]),sub(t[2][0],t[0][0])))
        f.write('{%d,{%s},{%s},{%s}},\n'%(part,','.join('{%s}'%g(p) for p,_ in t),','.join('{%s}'%g(u) for _,u in t),g(nn)))
    f.write('};\nstatic const unsigned char skin_rgb[128*128*3] = {\n')
    b=tex.tobytes()
    for i in range(0,len(b),48): f.write(','.join(map(str,b[i:i+48]))+',\n')
    f.write('};\n')
# vista previa (3/4 frente y espalda)
im=Image.new('RGB',(800,800),(90,160,230)); d=ImageDraw.Draw(im)
for cx,yaw in((220,.7),(580,3.7)):
    c,s=math.cos(yaw),math.sin(yaw); L=[]
    for part,t in tris:
        q=[(p[0]*c+p[2]*s,p[1],-p[0]*s+p[2]*c) for p,_ in t]
        um=sum(u for _,(u,v) in t)/3; vm=sum(v for _,(u,v) in t)/3
        nn=norm(cross(sub(q[1],q[0]),sub(q[2],q[0])))
        k=.55+.45*abs(nn[0]*.4+nn[1]*.6+nn[2]*.7)
        L.append((sum(a[2] for a in q),[(cx+a[0]*380,760-a[1]*380) for a in q],tuple(int(v*k) for v in tex.getpixel((int(um),int(vm))))))
    for _,pts,col in sorted(L,key=lambda x:x[0]): d.polygon(pts,fill=col)
im.save('vista.png'); print(len(tris))
