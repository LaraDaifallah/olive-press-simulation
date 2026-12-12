"""Real stages + real QC + Supervisor; only the graphical window is a fixture.
Run sequentially, with no other simulation using the fixed FIFO paths.
"""
import os
from pathlib import Path
import queue
import re
import signal
import subprocess
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
FIFOS = [Path(p) for p in (
    '/tmp/olive_qc_fifo', '/tmp/olive_gui_fifo', '/tmp/asoura_telemetry_fifo')]


def run_case(name, hold_qc=False, faults=0, stubborn=False):
    # Fixed production FIFO names mean a concurrently running application is unsafe.
    if any(p.exists() for p in FIFOS):
        raise RuntimeError('Existing simulation FIFOs: close/clean that run first')
    with tempfile.TemporaryDirectory(prefix='asoura-regression-') as directory:
        directory = Path(directory)
        for program in ('reception', 'cleaning', 'washing', 'crushing',
                        'malaxation', 'pressing', 'qc'):
            (directory / program).symlink_to(ROOT / program)
        (directory / 'gui').symlink_to(ROOT / 'test_dashboard')
        cfg = directory / 'run.txt'
        settings = ['NUM_CONTAINERS = 1', 'CONTAINER_KG = 25', 'CHUNK_KG = 10',
                    f'FAULT_PROB_PCT = {faults}', 'MAX_ALARMS = 1']
        for stage in ('RECEPTION', 'CLEANING', 'WASHING', 'CRUSHING', 'MALAXATION', 'PRESSING'):
            settings += [f'{stage}_TIME_MS = {100 if hold_qc else 20}', f'{stage}_WORKERS = 1']
        cfg.write_text('\n'.join(settings) + '\n')
        process = subprocess.Popen([str(ROOT / 'supervisor'), str(cfg), str(directory)],
                                   cwd=ROOT, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, text=True,
                                   start_new_session=True)
        lines, messages = [], queue.Queue()

        def collect():
            for line in process.stdout:
                messages.put(line)
            messages.put(None)

        threading.Thread(target=collect, daemon=True).start()
        qc_pid = None
        qc_ready = paused = resumed = False
        stopped_at = None
        interrupted = False
        deadline = time.monotonic() + 15
        try:
            while True:
                if time.monotonic() > deadline:
                    raise RuntimeError(f'{name}: test deadline expired')
                if stubborn and stopped_at and not interrupted and \
                        time.monotonic() > stopped_at + 1:
                    # no time limit any more: the user presses Ctrl+C instead
                    os.kill(process.pid, signal.SIGINT)
                    interrupted = True
                try:
                    line = messages.get(timeout=0.1)
                except queue.Empty:
                    continue
                if line is None:
                    break
                lines.append(line)
                match = re.search(r'started qc\s+PID (\d+)', line)
                if match:
                    qc_pid = int(match.group(1))
                qc_ready |= '[QC] Monitoring all' in line
                if hold_qc and qc_pid and qc_ready and not paused:
                    os.kill(qc_pid, signal.SIGSTOP)
                    paused = True
                if hold_qc and paused and 'requesting final QC drain' in line:
                    os.kill(qc_pid, signal.SIGCONT)
                    resumed = True
                match = re.search(r'started washing\s+PID (\d+)', line)
                if stubborn and match:
                    # Stopped child cannot handle TERM; bounded KILL path must work.
                    os.kill(int(match.group(1)), signal.SIGSTOP)
                    stopped_at = time.monotonic()
            code = process.wait(timeout=2)
            output = ''.join(lines)
            assert code == (1 if faults else 0), output
            assert 'Children alive   : 0' in output, output
            if not faults and not stubborn:
                assert 'QC drain acknowledged' in output, output
                assert re.search(r'Batches finished\s*:\s*3\b', output), output
                assert re.search(r'Completed batches\s*:\s*3\b', output), output
            if hold_qc:
                assert paused and resumed, output
            if stubborn:
                assert 'needed SIGKILL' in output, output
            if faults:
                assert 'unique alarm limit reached' in output, output
            assert not any(p.exists() for p in FIFOS), output
            print(f'PASS: {name}')
        except BaseException:
            # Only this test's explicitly created process group is cleaned up.
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            process.wait()
            print(''.join(lines))
            raise


if __name__ == '__main__':
    run_case('normal completion and matching QC totals')
    run_case('QC backlog drained before normal shutdown', hold_qc=True)
    run_case('real injected fault reaches Supervisor policy', faults=100)
    run_case('unresponsive stage is force-stopped and reaped', stubborn=True)
