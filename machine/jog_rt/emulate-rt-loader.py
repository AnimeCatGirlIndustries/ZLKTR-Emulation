"""Original loader routines in QEMU, with isolated RAM and flash/RTOS stubs.

Never connects to hardware. The original packet consumer, serializer and flash
range worker stay unchanged. One staging-buffer literal is relocated to MPS2
RAM. Five callees are replaced by explicitly instrumented hooks, not peripherals.
"""
from pathlib import Path
import hashlib
import json
import re
import shutil
import struct
import subprocess
import time

from context import ROOT, IMAGE
WORKTREE = ROOT
OUT = ROOT / 'qemu-loader'
OUT.mkdir(exist_ok=True)
rows = json.loads((ROOT / 'rt-loader-segments.json').read_text())
FLASH, STAGING = 0x60000000, 0x60000000
STATE, PACKET = 0x2002cf6c, 0x20100000
TRACE, STOP, STACK, PARAM = 0x20200000, 0x00200000, 0x203ff000, 0x00300000
CAPACITY = 0x800000
socket = Path('loader.sock')
assert not (WORKTREE / socket).exists(), 'another harness is running'

asm = '''.syntax unified
.cpu cortex-m7
.thumb
.section .start_veneer,"ax"
b.w start_hook
.section .mail_veneer,"ax"
b.w mail_hook
.section .sleep_veneer,"ax"
b.w sleep_hook
.section .erase_veneer,"ax"
b.w erase_hook
.section .program_veneer,"ax"
b.w program_hook
.section .hooks,"ax"
.global erase_hook, program_hook, start_hook, mail_hook, sleep_hook, full_stream
.thumb_func
erase_hook:
  movs r2, #0
  movs r3, #1
  b emit
.thumb_func
program_hook:
  mov r12, r1
  mov r1, r2
  mov r2, r12
  movs r3, #2
emit:
  push {r4, r5}
  ldr r4, =0x20200000
  ldr r5, [r4]
  adds r12, r5, #1
  str r12, [r4]
  add r5, r4, r5, lsl #4
  adds r5, #64
  str r3, [r5]
  str r0, [r5, #4]
  str r1, [r5, #8]
  str r2, [r5, #12]
  ldr r0, [r4, #4]
  pop {r4, r5}
  bx lr
.thumb_func
start_hook:
  ldr r2, =0x20200000
  ldr r3, [r2, #8]
  adds r3, #1
  str r3, [r2, #8]
  str r1, [r2, #12]
  movs r0, #0
  bx lr
.thumb_func
mail_hook:
  ldr r3, =0x20200000
  ldr r0, [r3, #16]
  adds r0, #1
  str r0, [r3, #16]
  ldrb r0, [r2]
  str r0, [r3, #20]
  ldr r3, =0x2002cf6c
  movs r0, #0
  strb r0, [r3]
  str r0, [r2]
  movs r0, #4
  bx lr
.thumb_func
sleep_hook:
  movs r0, #0
  bx lr
.thumb_func
full_stream:
  push {r4, r5, r6, lr}
  ldr r4, =0x20100000
  ldr r6, =0x84a1
  movs r5, #0
1:
  rev r0, r5
  str r0, [r4, #8]
  mov r0, r4
  blx r6
  add r5, #1024
  cmp r5, #0x800000
  blo 1b
  pop {r4, r5, r6, pc}
'''
link = '''SECTIONS {
 .start_veneer 0xfbe : { *(.start_veneer) }
 .mail_veneer 0x194c : { *(.mail_veneer) }
 .sleep_veneer 0x1fdc : { *(.sleep_veneer) }
 .erase_veneer 0x827e : { *(.erase_veneer) }
 .program_veneer 0x82b8 : { *(.program_veneer) }
 .hooks 0x100000 : { *(.hooks) }
}
'''
(OUT / 'hooks.s').write_text(asm)
(OUT / 'hooks.ld').write_text(link)
subprocess.run(['arm-none-eabi-as', '-mcpu=cortex-m7', '-mthumb', '-o', str(OUT/'hooks.o'), str(OUT/'hooks.s')], check=True)
subprocess.run(['arm-none-eabi-ld', '-T', str(OUT/'hooks.ld'), '-o', str(OUT/'hooks.elf'), str(OUT/'hooks.o')], check=True)
symbols = subprocess.check_output(['arm-none-eabi-nm', str(OUT/'hooks.elf')], text=True)
driver = int(re.search(r'^([0-9a-f]+) T full_stream$', symbols, re.M)[1], 16)

def saved(name, data):
    path = OUT / name
    path.write_bytes(data)
    return path

commands = ['set pagination off', 'set confirm off', 'set endian little',
            f'target remote {socket}', f'hbreak *{STOP:#x}']
def restore(path, address):
    commands.append(f'restore {path} binary {address:#x}')
def invoke(address, r0=0, r1=0, r2=0):
    commands.extend(['set $xpsr = 0x01000000', f'set $sp = {STACK:#x}',
                     f'set $lr = {STOP|1:#x}', f'set $r0 = {r0:#x}',
                     f'set $r1 = {r1:#x}', f'set $r2 = {r2:#x}',
                     'set $r9 = 0', f'set $pc = {address:#x}', 'continue',
                     f'if $pc != {STOP:#x}', 'error unexpected stop', 'end',
                     f'if $sp != {STACK:#x}', 'error stack not restored', 'end'])
def dump(name, address, length):
    commands.append(f'dump binary memory {OUT/name} {address:#x} {address+length:#x}')
def assert_gdb(expr, description):
    commands.extend([f'if !({expr})', f'error {description}', 'end'])

# Verify all nine reconstructions against the original loader decompressor.
for i, row in enumerate(rows):
    source, end = int(row['input_start'],16), int(row['input_end'],16)
    dest = int(row['runtime_address'],16)
    dest = 0x20110000 if dest == 0x80000000 else dest
    size = row['output_bytes']
    restore(saved(f'decomp-param-{i}.bin', struct.pack('<III', (FLASH+source-PARAM)&0xffffffff, (end-source)*2, dest)), PARAM)
    restore(saved(f'decomp-guard-{i}.bin', b'\xa5'*16 + b'\xcd'*size + b'\xa5'*16), dest-16)
    invoke(0x6000262e, PARAM)
    assert_gdb(f'$r0 == {PARAM+12:#x}', 'decompressor continuation')
    dump(f'decomp-result-{i}.bin', dest-16, size+32)

restore(ROOT/'rt-loader-itcm.bin', 0)
for row in rows:
    dest = int(row['runtime_address'],16)
    if 0x20000000 <= dest < 0x20400000:
        restore(ROOT/row['file'], dest)
commands.append(f'load {OUT/"hooks.elf"}')
commands.append(f'set {{unsigned int}}0x8710 = {STAGING:#x}')

def crc(data):
    state = 0xffff
    for b in data:
        state ^= b
        for _ in range(8):
            state = (state >> 1) ^ (0x8408 if state&1 else 0)
    return state ^ 0xffff

crc_cases = [('check',b'123456789'), ('empty',b''), ('reply',bytes(8)),
             ('request',bytes(1036)), ('pattern',bytes((i*37+11)&255 for i in range(1036)))]
for name, payload in crc_cases:
    restore(saved(f'crc-{name}.bin', payload or b'\0'), PACKET)
    invoke(0x5ae4, PACKET, len(payload))
    assert_gdb(f'$r0 == {crc(payload):#x}', 'CRC mismatch')

def state(status=0, mode=0, offset=0, erase=0, program=0):
    return struct.pack('<BB2xIIIII',status,mode,erase,program,offset,17,23) + bytes(8)
def packet(mode=0, size=1024, total=CAPACITY, offset=0, opcode=1):
    return struct.pack('>BBHII',opcode,mode,size,total,offset) + bytes((i*37+11)&255 for i in range(1024)) + bytes(4)
def reset(name, st, pkt, failure=0):
    restore(saved(name+'-state.bin',st),STATE)
    restore(saved(name+'-packet.bin',pkt),PACKET)
    restore(saved(name+'-trace.bin',struct.pack('<Ii',0,failure)+bytes(56)),TRACE)

packet_cases = [
    ('user',state(),packet(),1,1024,0),
    ('all',state(),packet(mode=1),1,1024,0),
    ('service',state(),packet(mode=2),1,1024,0),
    ('force-rejected',state(),packet(mode=4),255,0,0),
    ('unknown-rejected',state(),packet(mode=3),255,0,0),
    ('wrong-capacity',state(),packet(total=CAPACITY-1),255,0,0),
    ('gap',state(),packet(offset=1024),255,0,0),
    ('duplicate',state(status=1,offset=1024),packet(),255,1024,0),
    ('oversized-block',state(),packet(size=1025),255,0,0),
    ('negative-length',state(),packet(size=65535),255,0,0),
    ('zero-length',state(),packet(size=0),1,0,0),
    ('other-opcode-ignored',state(),packet(opcode=2),0,0,0),
    ('error-latched',state(status=255),packet(),255,0,0),
    ('busy-ignored',state(status=2,offset=CAPACITY),packet(),2,CAPACITY,0),
    ('mode-latched',state(status=1,mode=0,offset=1024),packet(mode=4,offset=1024),1,2048,0),
    ('last-block',state(status=1,offset=CAPACITY-1024),packet(offset=CAPACITY-1024),2,CAPACITY,1),
    ('last-byte',state(status=1,offset=CAPACITY-1),packet(size=1,offset=CAPACITY-1),2,CAPACITY,1),
    ('past-end',state(status=1,offset=CAPACITY-1),packet(size=2,offset=CAPACITY-1),255,CAPACITY-1,0),
]
for name, st, pkt, status, offset, starts in packet_cases:
    reset(name,st,pkt)
    invoke(0x84a0,PACKET)
    assert_gdb(f'*(unsigned char*){STATE:#x} == {status}', name+' status')
    assert_gdb(f'*(unsigned int*){STATE+12:#x} == {offset}', name+' offset')
    assert_gdb(f'*(unsigned int*){TRACE+8:#x} == {starts}', name+' task count')
    dump(name+'-result.bin', STATE, 32)

# Execute all 8,192 intake calls on synthetic data; observe only the task start.
reset('full-stream',state(),packet())
invoke(driver)
assert_gdb(f'*(unsigned int*){STATE+12:#x} == {CAPACITY}', 'full stream offset')
assert_gdb(f'*(unsigned char*){STATE:#x} == 2', 'full stream state')
assert_gdb(f'*(unsigned int*){TRACE+8:#x} == 1', 'full stream start count')
dump('full-stream-memory.bin',STAGING,CAPACITY)
dump('full-stream-state.bin',STATE,32)

# Reply fields: byte 1 is deliberately left untouched by the serializer.
restore(saved('reply-state.bin',state(status=2,mode=1,offset=CAPACITY,erase=37,program=23)),STATE)
restore(saved('reply-before.bin',b'\xa5'*16),PACKET)
invoke(0x8488,PACKET)
dump('reply-after.bin',PACKET,16)

# Execute original programming orchestration, replacing only flash/RTOS callees.
worker_cases = [(0,0),(1,0),(2,0),(0,-1)]
for mode, failure in worker_cases:
    name = f'worker-{mode}-{failure}'
    reset(name,state(status=2,mode=mode,offset=CAPACITY),packet(),failure)
    invoke(0x8530,mode)
    calls = (0x7e0+0x7e00)+(0x1c+0x1c0 if mode==1 else 0)
    assert_gdb(f'*(unsigned int*){TRACE:#x} == {calls}', name+' call count')
    assert_gdb(f'*(unsigned int*){STATE+4:#x} == 100', name+' erase progress')
    assert_gdb(f'*(unsigned int*){STATE+8:#x} == 100', name+' program progress')
    dump(name+'-trace-result.bin',TRACE,64+calls*16)
    dump(name+'-state-result.bin',STATE,32)
commands.extend(['disconnect','quit'])
(OUT/'loader.gdb').write_text('\n'.join(commands)+'\n')

qemu, gdb = shutil.which('qemu-system-arm'), shutil.which('arm-none-eabi-gdb')
command = [qemu,'-M','mps2-an500','-cpu','cortex-m7','-display','none',
           '-serial','none','-monitor','none','-nic','none','-S',
           '-gdb',f'unix:{socket},server=on,wait=off',
           '-device',f'loader,file={IMAGE},addr={FLASH:#x},force-raw=on',
           '-d','guest_errors,unimp','-D',str(OUT/'guest.log')]
started = time.monotonic()
with (OUT/'qemu.stderr').open('w') as err:
    proc = subprocess.Popen(command,cwd=WORKTREE,stdout=err,stderr=err)
    try:
        deadline=time.monotonic()+5
        while not (WORKTREE/socket).exists():
            assert proc.poll() is None
            assert time.monotonic()<deadline
            time.sleep(.02)
        result=subprocess.run([gdb,'-nx','-nh','-q','--batch','-x',str(OUT/'loader.gdb')],
                              cwd=WORKTREE,capture_output=True,text=True,timeout=55)
        (OUT/'gdb.stdout').write_text(result.stdout)
        (OUT/'gdb.stderr').write_text(result.stderr)
        assert result.returncode==0,result.stderr+'\n'+result.stdout[-2000:]
    finally:
        proc.terminate()
        try: proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill(); proc.wait()
        (WORKTREE/socket).unlink(missing_ok=True)

for i,row in enumerate(rows):
    got=(OUT/f'decomp-result-{i}.bin').read_bytes()
    assert got[:16]==got[-16:]==b'\xa5'*16
    assert got[16:-16]==(ROOT/row['file']).read_bytes()
expected=bytes((i*37+11)&255 for i in range(1024))*8192
assert (OUT/'full-stream-memory.bin').read_bytes()==expected
assert (OUT/'reply-after.bin').read_bytes()==bytes([2,0xa5,37,23])+struct.pack('>I',CAPACITY)+b'\xa5'*8
workers=[]
for mode,failure in worker_cases:
    blob=(OUT/f'worker-{mode}-{failure}-trace-result.bin').read_bytes()
    count,fail,starts,smode,mail,opcode=struct.unpack_from('<6I',blob)
    got=[struct.unpack_from('<4I',blob,at) for at in range(64,len(blob),16)]
    expected=[(1,at,0x1000,0) for at in range(0x20000,CAPACITY,0x1000)]
    expected += [(2,at,0x100,STAGING+at) for at in range(0x20000,CAPACITY,0x100)]
    if mode==1:
        expected += [(1,at,0x1000,0) for at in range(0,0x1c000,0x1000)]
        expected += [(2,at,0x100,STAGING+at) for at in range(0,0x1c000,0x100)]
    assert got==expected
    assert mail==1 and opcode==2
    workers.append({'mode':mode,'injected_return':failure,'calls':count,
                    'all_addresses_lengths_sources_and_order_matched':True,
                    'reported_erase_percent':100,'reported_program_percent':100})
assert (OUT/'guest.log').stat().st_size==0,'unexpected MMIO or guest errors'
report={'scope':'Original RT loader subroutines with RAM relocation and explicit flash/RTOS stubs',
        'original_image_sha256':hashlib.sha256(IMAGE.read_bytes()).hexdigest(),
        'gdb_exit_status':result.returncode,'elapsed_seconds':round(time.monotonic()-started,3),
        'decompressed_regions':len(rows),'decompressed_bytes':sum(r['output_bytes'] for r in rows),
        'crc_cases':len(crc_cases),'packet_cases':[row[0] for row in packet_cases],
        'full_stream_blocks':8192,'full_stream_memory_match':True,'reply_fields_match':True,
        'worker_cases':workers,'guest_errors':0,
        'staging_relocation':{'original':'0x80800000','emulated':hex(STAGING),'literal':'0x8710'},
        'stubbed_entries':['0xfbe task start','0x194c RPC completion','0x1fdc task sleep',
                           '0x827e erase request','0x82b8 program request'],
        'limitations':['No reset, RTOS scheduling, real SPI or flash peripherals executed',
                       'Packet consumer invoked after the statically mapped CRC gate',
                       'Full stream uses synthetic image bytes',
                       'Flash calls recorded, not applied to a flash device']}
(OUT/'result.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report,indent=2))
