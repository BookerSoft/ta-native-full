#!/usr/bin/env python3
"""Plays the part of TA Forever's lobby client and connection adapter for one player.
usage: lobby.py host|join <name> <id> <own udp port> <peer name> <peer id> <peer ip:port> <gpgnet port> <console port> <seconds>"""
import socket,struct,sys,threading,time
role,name,me,uport,pname,pid,paddr,gp,con,secs=sys.argv[1:];me,pid,uport,gp,con,secs=map(int,(me,pid,uport,gp,con,secs))
t0=time.time()
# the connection adapter: the bridge sends to 127.0.0.1:6200, the other machine's adapter gets it on port 6113
inn=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);inn.bind(('127.0.0.1',6200));ext=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);ext.bind(('0.0.0.0',6113))
def relay(a,b,to):
    while 1:
        try:d=a.recv(65536);b.sendto(d,to)
        except OSError:pass
threading.Thread(target=relay,args=(inn,ext,(paddr.split(':')[0],6113)),daemon=True).start();threading.Thread(target=relay,args=(ext,inn,('127.0.0.1',uport)),daemon=True).start();paddr='127.0.0.1:6200'
def say(*a):print('%5.1f'%(time.time()-t0),*a,flush=True)
l=socket.socket();l.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1);l.bind(('127.0.0.1',gp));l.listen(1);say('ready');s,_=l.accept();say('bridge connected')
def send(cmd,*a):
    b=struct.pack('<I',len(cmd))+cmd.encode()+struct.pack('<I',len(a))
    for x in a:b+=b'\0'+struct.pack('<I',x) if isinstance(x,int) else b'\1'+struct.pack('<I',len(x))+x.encode()
    s.sendall(b);say('->',cmd,a)
def rd(n):
    b=b''
    while len(b)<n:
        k=s.recv(n-len(b))
        if not k:raise EOFError
        b+=k
    return b
def rx():
    try:
        while 1:
            c=rd(struct.unpack('<I',rd(4))[0]).decode();a=[]
            for _ in range(struct.unpack('<I',rd(4))[0]):
                t=rd(1)[0];v=struct.unpack('<I',rd(4))[0];a.append(v if t==0 else rd(v).decode('latin1'))
            say('<-',c,[x if not isinstance(x,str) or len(x)<120 else x[:120]+'...' for x in a])
    except (EOFError,OSError):say('bridge closed the connection')
threading.Thread(target=rx,daemon=True).start()
send('CreateLobby',0,uport,name+'/'+name,me,0);time.sleep(.5)
if role=='host':send('HostGame','Canal Crossing');time.sleep(.5);send('ConnectToPeer',paddr,pname+'/'+pname,pid)
else:send('JoinGame',paddr,pname+'/'+pname,pid)
time.sleep(2)
def console(m):
    c=socket.create_connection(('127.0.0.1',con));c.sendall(m.encode());time.sleep(.3);c.close();say('console',m)
import os
if role=='host':console('/fixed_positions 1');console('/startpositions '+os.environ.get('ORDER','1,2'))
console('/launch' if role=='join' else '/launch %d'%pid)
while time.time()-t0<secs:time.sleep(1)
