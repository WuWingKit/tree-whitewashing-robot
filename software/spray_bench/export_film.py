"""Convert a local or cloud recording into edit-friendly CSV and optional MP4 shots."""
import argparse
import csv
import json
from pathlib import Path
import subprocess


def export(log, video=None):
    records = [json.loads(line) for line in log.read_text('utf-8').splitlines()]
    if not records or records[0]['kind'] != 'start' or records[-1]['kind'] != 'end':
        raise ValueError('Incomplete session')
    zero = records[-1].get('video_start_ms')
    if zero is None:
        raise ValueError('No video timestamps')
    cameras = ('front', 'right')
    switch = None
    state = {}
    rows = []
    for event in records:
        if event['kind'] == 'state':
            state = event['state']
        if event['kind'] not in ('state', 'frame'):
            continue
        slot = event.get('slot')
        time = event['ms'] - zero
        if slot == 1 and switch is None:
            switch = time
        tree = state.get('tree') or [None] * 5
        sight = state.get('sight') or [None] * 2
        row = dict(video_ms=time, event=event['kind'], camera=cameras[slot] if slot is not None else '',
                   sequence=event.get('seq'), image_age_ms=event.get('age'), device_ms=state.get('device_ms'),
                   phase=tree[1], fault=tree[2], slide_stage=state.get('state'), pulses=state.get('position'),
                   limits=state.get('limits', {}).get('flags'), servo_target=state.get('servo'),
                   servo_tx=state.get('servo_tx'), pump_command=state.get('pump_command'),
                   pump_output=state.get('pump_output'), mixer_output=state.get('mixer_output'),
                   left=state.get('wheel_left'), right=state.get('wheel_right'), vision_slot=sight[0],
                   vision_code=sight[1])
        for i, cps in enumerate(state.get('encoders', {}).get('cps', [])):
            row['wheel%d_cps' % i] = cps
        for i, label in enumerate(('work', 'front', 'rear')):
            sample = (state.get('tof') or [None]*3)[i]
            mm, status, seq, age = sample or [None]*4
            row[label+'_mm'] = mm if status == 0 and age < 500 else None
            row[label+'_status'] = status
            row[label+'_seq'] = seq
            row[label+'_age_ms'] = age
        rows.append(row)
    csv_file = log.with_suffix('.csv')
    with csv_file.open('x', newline='', encoding='utf-8-sig') as f:
        writer = csv.DictWriter(f, fieldnames=list(dict.fromkeys(k for row in rows for k in row)))
        writer.writeheader()
        writer.writerows(rows)
    print(csv_file, 'right_ms =', switch)
    if video:
        if switch is None or switch <= 0:
            raise ValueError('No two-camera transition, kept the original recording')
        for label, option in zip(cameras, ('-t', '-ss')):
            out = log.with_name(log.stem+'_'+label+'.mp4')
            subprocess.run(['ffmpeg', '-v', 'error', '-n', '-i', str(video), option, str(switch/1000),
                            '-an', '-vf', 'fps=25', '-c:v', 'libx264', '-crf', '16', '-pix_fmt', 'yuv420p',
                            '-movflags', '+faststart', str(out)], check=True)
            print(out)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('video', type=Path, nargs='?')
    args = parser.parse_args()
    export(args.log, args.video)
