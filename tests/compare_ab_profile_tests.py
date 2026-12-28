"""Exercise the actual paired log reader with complete and incomplete runs."""
from pathlib import Path
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from compare_ab_profile import read, compare

identity = '0123456789abcdef'
context = '1:240SX:baseline:0:weight=0,engine-a=1:720:0:1:1:0:0:on:1:1:0:1:1:1:0:1'
route = f'identity={identity} frames=1 context={context}'
sample = f"""RUN_STATS build=sample CPU_HZ=1 CPU_OK=1 GPU_HZ=2 GPU_OK=1 EMC_HZ=3 EMC_OK=1
AB_ROUTE {route}
AB_RESULT mode=record frames=1 expected=1 valid=1 saved=1 cancelled=0 error=
AB_CPU_COLUMNS frame,tick,ticks,active,work_ms
AB_CPU 1,2,2,1,0.5
AB_GPU_COLUMNS frame,tick,valid,total_ms
AB_GPU 1,2,1,0.2
"""

with tempfile.TemporaryDirectory(prefix='ab-profile-', dir=Path.cwd()) as directory:
    a, b = Path(directory)/'a.log', Path(directory)/'b.log'
    def replay(text):
        return text.replace('mode=record', 'mode=replay').replace('saved=1', 'saved=0')

    def pair(left, right):
        a.write_text(left, encoding='ascii')
        b.write_text(right, encoding='ascii')
        return compare(read(a), read(b))

    valid = pair(sample, replay(sample))
    if (valid['paired_frames'] != 1 or valid['route'].get('context') != context or
            valid['metrics']['CPU.work_ms']['B']['mean'] != 0.5):
        raise AssertionError('valid paired route lost')
    # Both A and B can be replays, including a minimal replay compared
    # with a detailed capture. Extra stage timings are optional.
    detailed = sample.replace('work_ms', 'work_ms,sim_ms').replace('0.5', '0.5,0.1')
    pair(replay(detailed), replay(sample))
    idle = (sample.replace('frames=1', 'frames=2').replace('expected=1', 'expected=2')
            + 'AB_CPU 2,3,1,0,0.4\n')
    if pair(idle, replay(idle))['paired_frames'] != 1:
        raise AssertionError('unexpected idle GPU frame')
    for count in (0, 8):
        edge = sample.replace('1,2,2,1,0.5', f'1,{count},{count},1,0.0').replace('1,2,1,0.2', f'1,{count},1,0.0')
        pair(edge, replay(edge))
    rejected = []
    def reject(name, left, right):
        try:
            pair(left, right)
        except ValueError:
            return
        rejected.append(name)

    for name, left, right in [
        ('no fields', route, ''),
        ('short identity', identity, identity[:-1]),
        ('missing context', 'context='+context, ''),
        ('duplicate identity', identity, identity+' identity='+identity),
        ('duplicate result', 'valid=1', 'valid=0 valid=1'),
        ('wrong expected count', 'expected=1', 'expected=2'),
        ('wrong route count', 'frames=1 context', 'frames=2 context'),
        ('missing GPU', 'AB_GPU 1,2,1,0.2', ''),
        ('cancelled', 'cancelled=0', 'cancelled=1'),
    ]:
        broken = sample.replace(left, right)
        reject(name, broken, replay(broken))
    reject('different identities', sample, replay(sample.replace(identity, identity[::-1])))
    reject('saved replay', sample, sample.replace('mode=record', 'mode=replay'))
    reject('unsaved record', sample.replace('saved=1', 'saved=0'), replay(sample))
    invalid = idle.replace('1,0,0.4', '1,2,0.4')
    reject('invalid active', invalid, replay(invalid))
    for count in ('-1', '0.5', '9'):
        broken = sample.replace('1,2,2,1,0.5', '1,2,'+count+',1,0.5')
        reject('ticks='+count, broken, replay(broken))
    for tick in ('-1', '1.5'):
        broken = sample.replace('1,2,', '1,'+tick+',')
        reject('tick='+tick, broken, replay(broken))
    for name, broken in [
        ('negative work', sample.replace('0.5', '-0.5')),
        ('negative GPU', sample.replace('0.2', '-0.2')),
        ('negative stage', detailed.replace('0.1', '-0.1')),
        ('duplicate active', sample.replace('active,', 'active,active,').replace('2,1,0.5', '2,0,1,0.5')),
        ('duplicate GPU valid', sample.replace('valid,', 'valid,valid,').replace('2,1,0.2', '2,0,1,0.2')),
        ('missing work_ms', sample.replace(',work_ms', '').replace(',0.5', '')),
        ('missing total_ms', sample.replace(',total_ms', '').replace(',0.2', '')),
        ('repeated header', sample.replace('AB_CPU 1', 'AB_CPU_COLUMNS frame,tick,ticks,active,work_ms\nAB_CPU 1')),
    ]:
        reject(name+' in A', broken, replay(sample))
        reject(name+' in B', sample, replay(broken))
    if rejected:
        raise AssertionError('accepted '+', '.join(rejected))
print('PASS paired A/B identity, result and complete table checks')
