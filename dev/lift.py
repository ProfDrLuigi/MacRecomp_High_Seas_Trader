"""Translate relocation-aware 386 basic blocks into portable C++.

The generated units are private build products. At runtime the program
uses one flat address space with separate selectors for low DOS memory.
"""
from pathlib import Path
from le import image, LOAD
import sys

import iced_x86 as X
R, K, M, F = X.Register, X.OpKind, X.Mnemonic, X.FlowControl
names = {v:k for k,v in vars(M).items() if not k.startswith('_')}
regs = {v:k for k,v in vars(R).items() if not k.startswith('_')}
def discover(mem,fix,entry,limit):
    insns, targets, starts = {}, set(), {entry}
    seeds = [entry, 0x172246, 0x17228e, 0x168764, *range(0x17ce3c, 0x17d13c, 3)]
    seen = set()
    while seeds:
        ip = seeds.pop()
        if ip in seen or ip in insns or not LOAD <= ip < limit:
            continue
        seen.add(ip)
        starts.add(ip)
        for ins in X.Decoder(32,mem[ip:limit],ip=ip):
            if ins.ip in insns or ins.is_invalid: break
            insns[ins.ip] = ins
            if ins.flow_control in (F.CALL,F.UNCONDITIONAL_BRANCH,F.CONDITIONAL_BRANCH):
                targets.add(ins.near_branch_target)
                seeds.append(ins.near_branch_target)
            if ins.flow_control in (F.CALL,F.INDIRECT_CALL,F.CONDITIONAL_BRANCH,F.INTERRUPT):
                starts.add(ins.next_ip)
            if ins.flow_control in (F.RETURN,F.INDIRECT_BRANCH,F.UNCONDITIONAL_BRANCH,F.EXCEPTION):
                break
        if not seeds:
            # Follow relocated pointers including switch tables, callbacks and CRT initializers.
            for ins in list(insns.values()):
                if ins.flow_control not in (F.INDIRECT_BRANCH, F.INDIRECT_CALL) or ins.memory_index==R.NONE:
                    continue
                addr = ins.memory_displacement
                while addr in fix and LOAD <= fix[addr] < limit:
                    seeds.append(fix[addr])
                    addr += 4
            for addr, target in fix.items():
                if not LOAD<=target<limit or target in seen or target in insns: continue
                op=insns.get(addr-1)
                if op and op.mnemonic==M.MOV and op.op1_kind==K.IMMEDIATE32:seeds.append(target)
                if addr>=0x190000:seeds.append(target)
                if addr<0x190000 and all(a not in insns for a in range(addr-3,addr+4)) and (addr+4 in fix or addr-4 in fix):seeds.append(target)
            starts.update(seeds)
    starts.update(targets)
    return insns,starts

condition = {
    'E':'c.z()', 'NE':'!c.z()', 'A':'!c.carry()&&!c.z()', 'AE':'!c.carry()',
    'B':'c.carry()', 'BE':'c.carry()||c.z()', 'S':'c.sign()', 'NS':'!c.sign()',
    'L':'c.sign()!=c.overflow()', 'GE':'c.sign()==c.overflow()',
    'LE':'c.z()||c.sign()!=c.overflow()', 'G':'!c.z()&&c.sign()==c.overflow()',
    'O':'c.overflow()', 'NO':'!c.overflow()', 'P':'c.parity()', 'NP':'!c.parity()'
}
def num(v):
    return hex(v & 0xffffffff)+'u'

def register(r):
    n = regs[r]
    if n in ('CS','DS','ES','SS','FS','GS'):
        return 'c.seg['+str(r-R.ES)+']'
    if n.startswith('ST'): return 'c.st('+n[2:]+')'
    if n.startswith('CR'): return 'c.control'
    if n in ('AH','BH','CH','DH'):
        return 'c.high('+str(r-R.AH)+')'
    idx = X.RegisterExt.number(r)
    size = X.RegisterExt.size(r)
    if size==4:return f'c.r[{idx}]'
    return f'c.low<{size}>({idx})'

def addr(i, use_seg=True):
    terms = []
    if use_seg and i.memory_segment not in (R.CS,R.SS,R.NONE):
        terms.append(f'c.base({i.memory_segment-R.ES})')
    if i.memory_base: terms.append(register(i.memory_base))
    if i.memory_index: terms.append(f'{register(i.memory_index)}*{i.memory_index_scale}u')
    if i.memory_displacement or not terms: terms.append(num(i.memory_displacement))
    return '+'.join(terms)

def size(i,n):
    if i.op_kind(n)==K.REGISTER:return X.RegisterExt.size(i.op_register(n))
    if i.op_kind(n)==K.MEMORY:return X.MemorySizeExt.size(i.memory_size)
    return 4

def val(i,n):
    k = i.op_kind(n)
    if k==K.REGISTER:return register(i.op_register(n))
    if k==K.MEMORY:return f'c.get<{size(i,n)}>({addr(i)})'
    if k==K.NEAR_BRANCH32:return num(i.near_branch_target)
    if k in (K.IMMEDIATE8,K.IMMEDIATE8TO16,K.IMMEDIATE8TO32,K.IMMEDIATE16,K.IMMEDIATE32,K.IMMEDIATE8_2ND):
        return num(i.immediate(n))
    raise ValueError(str(i))

def assign(i,n,expr):
    k = i.op_kind(n)
    if k==K.MEMORY:return f'c.put<{size(i,n)}>({addr(i)},{expr});'
    reg=i.op_register(n)
    if R.AH<=reg<=R.BH:return f'c.putHigh({reg-R.AH},{expr});'
    if R.ES<=reg<=R.GS or R.EAX<=reg<=R.EDI or R.ST0<=reg<=R.ST7 or reg==R.CR0:
        return f'{register(reg)}={expr};'
    return f'c.putLow<{size(i,n)}>({X.RegisterExt.number(reg)},{expr});'

def floating(i,op):
    n = i.op_count
    if op in ('FLD1','FLDZ','FLDPI','FLDLG2','FLDLN2'):
        return 'c.pushFp('+{"FLD1":"1.0","FLDZ":"0.0","FLDPI":"3.141592653589793","FLDLG2":"0.3010299956639812","FLDLN2":"0.6931471805599453"}[op]+');'
    if op=='FNINIT':return 'c.initFp();'
    if op=='FCHS':return 'c.st(0)=-c.st(0);'
    if op=='FABS':return 'c.st(0)=std::fabs(c.st(0));'
    if op=='FRNDINT':return 'c.st(0)=c.roundFp(c.st(0));'
    if op=='FSQRT':return 'c.st(0)=std::sqrt(c.st(0));'
    if op=='FPATAN':return 'c.st(1)=std::atan2(c.st(1),c.st(0)); c.popFp();'
    if op=='FYL2X':return 'c.st(1)*=std::log2(c.st(0)); c.popFp();'
    if op=='FNSTSW':return assign(i,0,'c.status')
    if op=='FNSTCW':return assign(i,0,'c.fcontrol')
    if op=='FLDCW':return 'c.fcontrol='+val(i,0)+';'
    if op=='FXCH':return f'std::swap(c.st(0),{val(i,n-1)});'
    if op in ('FNSAVE','FRSTOR'):return f'c.fpState({addr(i)},{int(op=="FNSAVE")});'
    if op=='FTST':return 'c.compareFp(0);'
    if op=='FCOMPP':return 'c.compareFp(c.st(1)); c.popFp(); c.popFp();'
    if op in ('FST','FSTP','FIST','FISTP'):
        if i.op0_kind==K.MEMORY:
            precision=size(i,0)
            method='writeInt' if op.startswith('FI') else 'writeFloat'
            expr=f'c.{method}<{precision}>({addr(i)},c.st(0));'
        else:expr=assign(i,0,'c.st(0)')
        return expr+(' c.popFp();' if op.endswith('P') else '')
    if i.op_kind(n-1)==K.MEMORY:
        method='readInt' if op.startswith('FI') else 'readFloat'
        operand=f'c.{method}<{size(i,n-1)}>({addr(i)})'
    else:operand=val(i,n-1)
    if op in ('FLD','FILD'):return 'c.pushFp('+operand+');'
    if op in ('FCOM','FICOM','FCOMP'):
        return 'c.compareFp('+operand+');'+(' c.popFp();' if op.endswith('P') else '')
    dest=val(i,0) if n==2 else 'c.st(0)'
    if 'ADD' in op:result=f'{dest}+{operand}'
    elif 'MUL' in op:result=f'{dest}*{operand}'
    elif 'SUBR' in op:result=f'{operand}-{dest}'
    elif 'SUB' in op:result=f'{dest}-{operand}'
    elif 'DIVR' in op:result=f'{operand}/{dest}'
    elif 'DIV' in op:result=f'{dest}/{operand}'
    else:raise ValueError(op)
    return dest+'='+result+';'+(' c.popFp();' if op.endswith('P') else '')

def translate(i):
    op=names[i.mnemonic]
    n=i.op_count
    w=size(i,0) if n else 4
    a=lambda:val(i,0)
    b=lambda:val(i,1)
    put=lambda expr:assign(i,0,expr)
    if op in ('NOP','WAIT'):return ''
    if op=='MOV' or op=='MOVZX':return put(b())
    if op=='MOVSX':return put(f'c.signedValue<{size(i,1)}>({b()})')
    if op=='LEA':return put(addr(i,False))
    if op in ('ADD','ADC','SUB','SBB','CMP','AND','OR','TEST','XOR','INC','DEC','NEG'):
        if op=='NEG':x,y='0',a()
        else:x,y=a(),b() if n==2 else '1'
        mode={'CMP':'SUB','TEST':'AND','INC':'INC','DEC':'DEC','NEG':'SUB'}.get(op,op)
        expr=f'c.alu<{w},Op::{mode}>({x},{y})'
        return expr+';' if op in ('CMP','TEST') else put(expr)
    if op in ('SHL','SAL','SHR','SAR','ROL','ROR','RCL','RCR','SHLD','SHRD'):
        mode='SHL' if op=='SAL' else op
        extra=','+val(i,2) if n==3 else ''
        return put(f'c.shift<{w},Op::{mode}>({a()},{b()}{extra})')
    if op=='NOT':return put('~'+a())
    if op=='XCHG':return '{auto v='+a()+';auto u='+b()+';'+put('u')+assign(i,1,'v')+'}'
    if op in ('DIV','IDIV','MUL') or op=='IMUL' and n==1:return f'c.mulDiv<{w},Op::{op}>({a()});'
    if op=='IMUL':return put(f'c.mul<{w}>({a() if n==2 else b()},{val(i,n-1)})')
    if op=='CDQ':return 'c.r[2]=int32_t(c.r[0])<0?~0u:0;'
    if op=='CBW':return 'c.putLow<2>(0,int8_t(c.r[0]));'
    if op=='CWDE':return 'c.r[0]=int16_t(c.r[0]);'
    if op in ('PUSH','PUSHFD','PUSHF'):
        return f'c.push<{abs(i.stack_pointer_increment)}>({a() if n else "c.flags"});'
    if op in ('POP','POPFD','POPF'):
        expr=f'c.pop<{i.stack_pointer_increment}>()'
        return put(expr) if n else 'c.flags='+expr+';'
    if op=='PUSHAD':return 'c.pushAll();'
    if op=='POPAD':return 'c.popAll();'
    if op=='LEAVE':return 'c.r[4]=c.r[5];c.r[5]=c.pop<4>();'
    if op=='ENTER':return f'c.push<4>(c.r[5]);c.r[5]=c.r[4];c.r[4]-={a()};'
    if op in ('CLD','STD','CLI','STI','STC','CLC','CMC'):
        return {'CLD':'c.flags&=~1024u;','STD':'c.flags|=1024u;','CLI':'c.flags&=~512u;',
                'STI':'c.flags|=512u;','STC':'c.flags|=1;','CLC':'c.flags&=~1u;','CMC':'c.flags^=1;'}[op]
    if op=='SAHF':return 'c.flags=(c.flags&~0xd5u)|(c.high(0)&0xd5u);'
    if op=='LAHF':return 'c.putHigh(0,c.flags|2);'
    if op=='CALL' and i.op0_kind not in (K.FAR_BRANCH16,K.FAR_BRANCH32):
        return f'{{auto dst={a()};c.push<4>({num(i.next_ip)});return dst;}}'
    if op=='JMP':return 'return '+a()+';'
    if op in ('RET','RETF','IRETD'):
        extra='c.seg[1]=c.pop<4>();' if op!='RET' else ''
        if op=='IRETD':extra+='c.flags=c.pop<4>();'
        if n:extra+=f'c.r[4]+={a()};'
        return '{auto dst=c.pop<4>();'+extra+'return dst;}'
    if op=='JECXZ':return f'if(!c.r[1])return {a()};'
    if op.startswith('J'):return f'if({condition[op[1:]]})return {a()};'
    if op.startswith('LOOP'):return f'if(--c.r[1]'+({'LOOPE':'&&c.z()','LOOPNE':'&&!c.z()'}.get(op,''))+f')return {a()};'
    if op.startswith('SET'):return put('('+condition[op[3:]]+')')
    if op=='INT':return f'c.ip={num(i.ip)};c.interrupt({a()});'
    if op=='IN':return put(f'c.input({b()})')
    if op=='OUT':return f'c.output({a()},{b()});'
    if op in ('LES','LDS'):return f'{{auto p={addr(i)};'+put('c.get<4>(p)')+f'c.seg[{0 if op=="LES" else 3}]=c.get<2>(p+4);}}'
    if op in ('MOVSB','MOVSW','MOVSD','STOSB','STOSW','STOSD','LODSB','LODSW','LODSD','SCASB','SCASW','SCASD','CMPSB','CMPSW','CMPSD'):
        count='1' if i.has_rep_prefix else '2' if i.has_repne_prefix else '0'
        return f'c.stringOp<{dict(B=1,W=2,D=4)[op[-1]]},Op::{op[:4]}>({count},{i.memory_segment-R.ES});'
    if op=='LSL':return put('0xffffffffu')+'c.flags|=64;'
    if op.startswith('F'):return floating(i,op)
    raise ValueError(op)

def generate(binary,folder):
    mem,fix,entry,stack,limit=image(binary)
    insns,starts=discover(mem,fix,entry,limit)
    units={}
    unsupported={}
    for ip,ins in sorted(insns.items()):
        chunk=ip>>14
        group=units.setdefault(chunk,[])
        if ip in starts or not group or group[-1][0].next_ip!=ip:
            start=True
        else:start=False
        try:op=translate(ins)
        except (ValueError,KeyError,IndexError):
            unsupported[ip]=str(ins)
            op=f'return c.unsupported({num(ip)});'
        group.append((ins,start,op))
    folder.mkdir(parents=True,exist_ok=True)
    for chunk,group in units.items():
        lines=['#include "cpu.h"',f'uint32_t unit{chunk}(CPU& c) {{','    switch(c.ip){']
        for n,(ins,first,op) in enumerate(group):
            if first:lines.append('    case '+num(ins.ip)+':')
            if op:lines.append('        '+op)
            if n==len(group)-1 or group[n+1][0].ip!=ins.next_ip:
                if not op.startswith(('return ','{auto dst=')):lines.append('        return '+num(ins.next_ip)+';')
        lines.extend(['    default: return c.unsupported(c.ip);','    }','}'])
        path=folder/f'unit{chunk}.cpp'
        source='\n'.join(lines)+'\n'
        if not path.exists() or path.read_text()!=source:
            path.write_text(source)
    table=['#include "cpu.h"']+[f'uint32_t unit{n}(CPU&);' for n in units]
    table+=['uint32_t step(CPU& c) {','    switch(c.ip>>14){']
    table.extend(f'    case {n}: return unit{n}(c);' for n in units)
    table.extend(['    default: return c.unsupported(c.ip);','    }','}'])
    (folder/'dispatch.cpp').write_text('\n'.join(table)+'\n')
    (folder/'image.bin').write_bytes(mem)
    print(f'{len(insns)} instructions, {len(units)} units, {len(unsupported)} unsupported sites')
    (folder/'unsupported.txt').write_text('\n'.join(f'{ip:x} {op}' for ip,op in unsupported.items()))

if __name__=='__main__':
    generate(Path(sys.argv[1]).read_bytes(),Path(sys.argv[2]))
