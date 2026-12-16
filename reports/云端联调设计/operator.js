'use strict';

const robotOperator = (() => {
  const element = id => document.getElementById(id);
  const controls = [...document.querySelectorAll('[data-drive]')];
  const slideButtons = [...document.querySelectorAll('[data-slide]')];
  const template = element('vision-template');
  const vision = template.content.firstElementChild.cloneNode(true);
  const cameraImage = vision.querySelector('img');
  const videoStatus = vision.querySelector('#video-status');
  const videoMessage = vision.querySelector('#video-message');
  const playback = vision.querySelector('#video-playback');
  const rotation = vision.querySelector('#camera-rotation');
  const channels = [...vision.querySelectorAll('[data-channel]')];
  const cameraSource = vision.querySelector('.source-label');
  const servoButtons = [...document.querySelectorAll('[data-servo]')];
  const servoHoldButtons = [...document.querySelectorAll('[data-servo-hold]')];
  if (robotLive) {
    cameraImage.alt = '车载相机实时画面';
    cameraSource.textContent = '实车画面';
    channels.forEach((button, index) => { button.textContent = '相机 ' + (index + 1); });
  } else {
    cameraImage.src = 'robot-v16.png';
    playback.hidden = true;
  }
  const directionLabels = {w: '前进', a: '左转', s: '后退', d: '右转'};
  const directionAliases = {ArrowUp: 'w', ArrowLeft: 'a', ArrowDown: 's', ArrowRight: 'd'};
  const rotationKey = 'tree-robot.camera-2.rotated';
  let framePort = 0, camera2Rotated = true;
  if (robotLive) {
    try { camera2Rotated = localStorage.getItem(rotationKey) !== '0'; } catch {}
  }
  let page = 'overview', scenario = 'online', channel = 0;
  let mixPending = null, mixMessage = '';
  const mixNote = document.createElement('p');
  mixNote.className = 'muted';
  element('toggle-mixer').parentElement.after(mixNote);
  let armed = false, motion = '', mixer = false, pump = false, test = '', heldActuator;
  let testTimer, arming = false, attempt = 0, message = '等待启用';
  const blockMessages = {
    ota_active: '主控正在升级，完成并重新上线后可启用操控。',
    command_offline: '等待小车连接云端，请检查 ESP32 的供电和 Wi‑Fi。',
    telemetry_offline: '小车控制连接在线，正在等待新的状态回报。',
    stm32_offline: 'STM32 状态异常，请检查主控供电及板间连接。',
    estop: '车端急停已触发，请在车旁解除后重试。',
    local_authorization: '车端尚未开放云端操控，请确认已更新车端固件或退出本地维护。',
    lan_control: '小车正在由局域网页操控，请先在局域网页停止并锁定。',
    spray_active: '喷涂台架尚未释放底盘，请在台架页停止并退出，等待车端确认。',
    camera_stale: '服务器未收到新画面，请确认相机连接或切换相机。',
  };

  function usable() {
    return page === 'control' && armed && (robotLive
      ? robotLive.granted && robotLive.vehicleConfirmed && !robotLive.paused && robotLive.hasState
      : scenario === 'online');
  }

  function updateOutputs(job) {
    if (!robotLive) return;
    const duty = Number(element('drive-duty').value) * 10;
    const [left, right] = {w: [duty, duty], s: [-duty, -duty], a: [-duty, duty], d: [duty, -duty]}[motion] || [0, 0];
    robotLive.controls({left, right, mixer: Number(mixer), pump: Number(pump)}, job, heldActuator);
  }

  function slideFrequency() {
    const pulses = Number(element('slide-ppr').value);
    const lead = Number(element('slide-lead').value);
    if (!Number.isInteger(pulses) || pulses<1 || pulses>100000 || !Number.isFinite(lead) || lead<0.01 || lead>100) return 200;
    return Math.min(3600, Math.floor(10*pulses/lead));
  }

  function releaseActuator() {
    if (!heldActuator) return;
    const isServo = heldActuator.mode===3;
    heldActuator = undefined;
    message = isServo ? '已发送舵机停止指令' : '已发送滑台停止指令';
    updateOutputs();
    render();
  }

  function render() {
    const ready = usable();
    const onDeviceTest = robotLive?.state.telemetry?.actuator_test?.mode;
    const duty = element('drive-duty');
    const maxDuty = robotLive ? Number(robotLive.state.drive_max_duty ?? 200) / 10 : Number(duty.dataset.max);
    duty.max = String(maxDuty);
    const output = Number(duty.value);
    const lock = element('arm-state');
    const cloudState = robotLive?.state;
    if (robotLive) {
      const linkStatus = document.getElementById('control-link');
      if (linkStatus) {
        const gap = cloudState.input_gap_ms;
        const reason = robotLive.lockReason;
        linkStatus.textContent = '网页 ' + robotLive.transport + ' · 车端 ' +
          (cloudState.device_transport || 'HTTPS').toUpperCase() +
          (gap != null ? ' · 续约间隔 ' + gap + ' ms' : reason ? ' · 最近锁定 ' + reason : '');
      }
    }
    const unavailable = !robotLive ? ''
      : cloudState.lease_busy ? '另一个页面或操作员正在操控。'
      : blockMessages[cloudState.control_blocker] || (!cloudState.control_ready ? '正在读取小车状态…'
        : !robotLive.hasState ? '正在刷新车辆状态…' : '');
    lock.className = `badge ${ready ? 'good' : armed || arming ? 'warn' : 'off'}`;
    lock.textContent = robotLive?.paused ? '已暂停' : ready ? (robotLive ? '已启用' : '已启用 · 演示') : armed || arming ? '等待车端确认' : '已锁定';
    element('arm-preview').disabled = Boolean(arming || armed || (robotLive
      ? Boolean(unavailable)
      : scenario !== 'online'));
    element('duty-value').textContent = `${output}%`;
    element('motion-feedback').textContent = robotLive?.paused ? message : motion ? `${directionLabels[motion]} · ${output}%`
      : heldActuator ? (heldActuator.mode===3 ? '舵机长按' : `滑台长按 · ${heldActuator.value} Hz`) : test || unavailable || message;
    controls.forEach(button => {
      button.disabled = !ready || Boolean(test || onDeviceTest || heldActuator);
      button.classList.toggle('active', button.dataset.drive === motion);
    });
    element('toggle-pump').disabled = !ready || Boolean(motion || test || onDeviceTest || heldActuator);
    element('toggle-pump').textContent = pump ? '关闭水泵' : '开启水泵';
    const upper = cloudState?.telemetry?.upper;
    const independent = upper?.mixer_independent;
    if (mixPending && (upper?.mixer_rev !== mixPending.rev || performance.now() >= mixPending.until)) {
      mixMessage = upper?.mixer_output === mixPending.on && upper?.mixer_rev !== mixPending.rev
        ? '' : '未确认，请核对输出后重试。';
      mixPending = null;
    }
    const mixKnown = typeof upper?.mixer_output === 'boolean';
    element('toggle-mixer').disabled = independent
      ? Boolean(!mixKnown || mixPending || !robotLive.hasState || !cloudState.control_ready || cloudState.lease_busy)
      : element('toggle-pump').disabled;
    element('toggle-mixer').textContent = mixPending ? '等待搅拌确认' :
      (independent ? upper.mixer_output : mixer) ? '关闭搅拌' : '开启搅拌';
    mixNote.textContent = independent ? mixMessage + '搅拌输出' + (mixKnown ? (upper.mixer_output ? '已开' : '已关') : '未知') +
      '。上电自动开启，断联和锁车均保持。停搅拌请单独关闭。' :
      (upper ? '当前固件的搅拌随遥控锁定关闭。' : '等待搅拌状态。');
    const canJog = ready && !motion && !pump && !mixer && !test && !onDeviceTest && !heldActuator;
    const testStatus = robotLive?.state.telemetry?.actuator_test;
    const compatible = !robotLive || testStatus?.protocol === 'zp10s-finite-v1';
    servoButtons.forEach(button => { button.disabled = !canJog || !compatible || Boolean(robotLive && !testStatus?.servo); });
    servoHoldButtons.forEach(button => {
      const holding = heldActuator?.mode===3 && heldActuator.value===Number(button.dataset.servoHold);
      button.disabled = !holding && (!canJog || !compatible || Boolean(robotLive && !testStatus?.servo_hold));
    });
    const slideAvailable = !robotLive || testStatus?.slide_hold;
    slideButtons.forEach((button,index) => {button.disabled = heldActuator?.mode!==index+5 &&
      (!canJog || !slideAvailable || slideFrequency()<16);});
    element('actuator-note').textContent = !slideAvailable ? '长按滑台需要配套的 ESP32 和 STM32 固件。'
      : !element('slide-ppr').value || !element('slide-lead').value ? '导程或细分未知，当前使用 200 Hz 校准档。'
      : slideFrequency()<16 ? '计算频率低于 16 Hz，请核对校准值。'
      : `目标频率 ${slideFrequency()} Hz，按 10 mm/s 和 3600 Hz 上限换算。`;

    const available = robotLive ? robotLive.hasVideo : scenario === 'online' || (scenario === 'degraded' && channel === 0);
    channels.forEach(button => button.setAttribute('aria-pressed', String(Number(button.dataset.channel) === channel)));
    const held = robotLive && !available && robotLive.hasPicture && framePort === channel + 1;
    const visible = available || held;
    cameraImage.hidden = !visible;
    videoMessage.hidden = !!visible;
    cameraSource.hidden = !visible;
    if (robotLive) cameraSource.textContent = held ? '保留上一帧 · 非实时' : '实车画面';
    videoMessage.textContent = robotLive ? (robotLive.playingVideo ? '等待车端上传相机画面' : '画面已暂停')
      : scenario === 'offline' ? '设备离线，等待新画面' : '此相机未连接';
    videoStatus.textContent = `Hub 端口 ${channel + 1} · ${available ? (robotLive ? '实时画面' : '模拟画面') : held ? '等待新帧，请勿根据旧画面行驶' : '无实时画面，请在能直接看见小车时操控'}`;
    if (robotLive) {
      const state = robotLive.state, t = state.telemetry, c = t?.cameras?.[channel], v = t?.visual_center;
      const details = element('frame-health');
      if (details) {
        const delay = state.telemetry_age_ms;
        const source = !state.device_online ? '车端遥测离线' : t?.lan_control ? '热点或台架占用中'
          : c?.spi_online === false ? 'STM32 图像链路离线' : c?.present === false ? '未检测到相机'
          : c?.frame_age_ms == null || c.frame_age_ms > 1200 ? '等待 USB 新帧'
          : !available ? '车端已采集，等待传输或解码' : '云端帧龄 '+(state.frame_age_ms ?? '—')+' ms';
        const fresh = channel === 1 && framePort === 2 && available && v?.fresh && v.true_center_known &&
          Number.isFinite(delay) && Number.isFinite(v.sample_age_ms) && v.sample_age_ms + delay < (v.required_frames===2?500:350) && robotLive.hasState;
        details.textContent = !robotLive.playingVideo ? '' : source + (c?.stream_restarts ? ' · 车端重选 '+c.stream_restarts+' 次' : '') + (channel === 1 ?
          (fresh ? (v.centered ? ' · 已对齐（仅提示）' : ' · 偏差 '+v.horizontal_error_px+' px') : ' · 暂无可靠中心') : '');
      }
      rotation.hidden = channel !== 1;
      rotation.setAttribute('aria-pressed', String(camera2Rotated));
      cameraImage.classList.toggle('camera-rotated', framePort === 2 && camera2Rotated);
      playback.textContent = robotLive.playingVideo ? '暂停画面' : '播放画面';
      playback.setAttribute('aria-pressed', String(robotLive.playingVideo));
      return;
    }
    const transform = {w: 'scale(1.13)', s: 'scale(1.01)', a: 'translateX(-4%) scale(1.12)', d:'translateX(4%) scale(1.12)'};
    cameraImage.style.transform = transform[motion] || 'scale(1.05)';
  }

  function lock(note = '已停止并锁定', notify = true, reason = 'manual_stop') {
    ++attempt;
    if (notify) robotLive?.stop(true,reason);
    armed = arming = false;
    motion = test = '';
    heldActuator = undefined;
    pump = mixer = false;
    clearTimeout(testTimer);
    message = note;
    render();
  }

  rotation.onclick = () => {
    if (!robotLive || channel !== 1) return;
    camera2Rotated = !camera2Rotated;
    try { localStorage.setItem(rotationKey, camera2Rotated ? '1' : '0'); } catch {}
    render();
  };

  playback.onclick = () => {
    if (!robotLive) return;
    robotLive.playVideo(!robotLive.playingVideo);
    render();
  };

  function release() {
    if (!motion) return;
    motion = '';
    message = robotLive ? '已发送停车指令' : '底盘已停车';
    updateOutputs();
    render();
  }

  function start(direction) {
    if (!usable() || test || heldActuator || robotLive?.state.telemetry?.actuator_test?.mode || motion === direction) return;
    motion = direction;
    updateOutputs();
    render();
  }

  function jog(text, duration, mode, value) {
    if (!usable() || motion || pump || mixer || test || heldActuator) return;
    test = text;
    updateOutputs({mode, value});
    render();
    if (robotLive) return;
    testTimer = setTimeout(() => {
      test = '';
      message = robotLive ? '请查看车端状态确认' : '点动已完成 · 模拟';
      render();
    }, duration);
  }

  element('arm-preview').onclick = async () => {
    if (page !== 'control' || scenario !== 'online' || arming || armed) return;
    const stamp = ++attempt;
    try {
      if (robotLive) {
        arming = true;
        render();
        if (!await robotLive.arm() || stamp !== attempt) return;
      }
      armed = true;
      message = '按住方向键开始';
    } catch (error) {
      if (stamp === attempt) lock(error.message || '启用失败');
    } finally {
      if (stamp === attempt) arming = false;
      render();
    }
  };
  element('stop-preview').onclick = () => lock();
  element('drive-duty').oninput = () => { updateOutputs(); render(); };
  element('toggle-pump').onclick = () => { if (usable() && !motion && !test) { pump = !pump; updateOutputs(); render(); } };
  element('toggle-mixer').onclick = async () => {
    const upper = robotLive?.state.telemetry?.upper;
    if (upper?.mixer_independent) {
      if (element('toggle-mixer').disabled) return;
      const pending = {rev:upper.mixer_rev, on:!upper.mixer_output, until:performance.now()+2700};
      mixPending = pending;
      mixMessage = '';
      render();
      try { await robotLive.setMixer(pending.on,pending.rev); }
      catch (error) {
        if (pending === mixPending) { mixPending=null; mixMessage=error.message+'。'; render(); }
      }
      return;
    }
    if (usable() && !motion && !test) { mixer = !mixer; updateOutputs(); render(); } };
  servoButtons.forEach(button => {
    button.onclick = () => jog(button.textContent, 700, 4, Number(button.dataset.servo));
  });
  function bindActuatorHold(button, mode, value) {
    button.onpointerdown = event => {
      if (event.button!==0 || !event.isPrimary || button.disabled || heldActuator || !usable()) return;
      event.preventDefault();
      button.setPointerCapture(event.pointerId);
      heldActuator = {mode, value:value()};
      updateOutputs();
      render();
    };
    button.onpointerup = button.onpointercancel = button.onlostpointercapture = releaseActuator;
    button.oncontextmenu = event => event.preventDefault();
  }
  slideButtons.forEach((button,index)=>bindActuatorHold(button,index+5,slideFrequency));
  servoHoldButtons.forEach(button=>bindActuatorHold(button,3,()=>Number(button.dataset.servoHold)));
  for (const id of ['slide-ppr','slide-lead']) element(id).oninput = () => {releaseActuator();render();};
  controls.forEach(button => {
    button.onpointerdown = event => {
      if (event.button !== 0 || !event.isPrimary) return;
      event.preventDefault();
      button.setPointerCapture(event.pointerId);
      start(button.dataset.drive);
    };
    button.onpointerup = button.onpointercancel = button.onlostpointercapture = release;
  });
  channels.forEach(button => {
    button.onclick = () => {
      const next = Number(button.dataset.channel);
      if (next === channel) return;
      channel = next;
      if (robotLive) robotLive.camera(channel + 1);
      else cameraImage.src = channel === 0 ? 'robot-v16.png' : 'robot-side.png';
      render();
    };
  });
  window.addEventListener('keydown', event => {
    if (page !== 'control' || element('console').hidden) return;
    if (event.code === 'Space' && !event.target.matches('button,input,select')) {
      event.preventDefault();
      lock();
      return;
    }
    if (event.target.matches('input,select')) return;
    const direction = directionAliases[event.key] || event.key.toLowerCase();
    if (directionLabels[direction] && usable()) { event.preventDefault(); if (!event.repeat) start(direction); }
  });
  window.addEventListener('keyup', event => {
    if ((directionAliases[event.key] || event.key.toLowerCase()) === motion) release();
  });
  window.addEventListener('blur', () => { if (armed || arming) lock('窗口失焦，已停止并锁定',true,'window_blur'); });
  window.addEventListener('pagehide', () => lock(undefined,true,'page_exit'));
  document.addEventListener('visibilitychange', () => { if (document.hidden && (armed || arming)) lock('页面已切走，已停止并锁定',true,'page_hidden'); });

  return {
    show(next) {
      if (page === 'control' && next !== 'control') lock(undefined,true,'view_change');
      page = next;
      if (next === 'control' || next === 'camera') {
        element(`${next}-vision`).append(vision);
        robotLive?.camera(channel + 1);
      } else robotLive?.camera(0);
      render();
    },
    setScenario(next) {
      if (scenario === next) return;
      scenario = next;
      lock(next === 'online' ? '网络恢复，请重新启用' : '连接异常，已停止并锁定');
    },
    lock,
    jobResult(reason) {
      clearTimeout(testTimer);
      test = '';
      heldActuator = undefined;
      message = reason;
      render();
    },
    pause(reason) {
      motion = test = '';
      heldActuator = undefined;
      pump = mixer = false;
      message = reason;
      render();
    },
    refresh: render,
    frame(url, port) {
      framePort = url ? port : 0;
      if (url) cameraImage.src = url;
      else cameraImage.removeAttribute('src');
      render();
    },
  };
})();
