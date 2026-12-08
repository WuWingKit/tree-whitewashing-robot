'use strict';

const byId = id => document.getElementById(id);
const routes = {
  overview: ['运行概览', 'TreeRobot-01 · ESP32-S3 / STM32F407'],
  control: ['远程操控', '演示操作 · 底盘、上装与相机'],
  camera: ['摄像头', 'STM32 USB2 Hub → SPI → ESP32'],
  ota: ['固件升级', '通过 HTTPS 升级 ESP32 或 STM32'],
  events: ['事件记录', 'TreeRobot-01 · 联调记录'],
};
const fixtures = {
  online: {
    label: '在线', tone: 'good', heartbeat: '最近心跳 2 秒前', cloud: '已连接', stm: '在线', rssi: '−58 dBm',
    sensors: [[68, '有效', 'good', '样本 0.2 秒前'], [74, '有效', 'good', '样本 0.2 秒前'], [95, '有效', 'good', '样本 0.3 秒前']],
    actuators: ['关闭', '关闭', '空闲', '限位未触发'],
    cameras: [['采集中', 'good', '1,284'], ['已连接', 'good', '624']],
    events: [['14:32:10', '相机 1 开始采集', 'info'], ['14:31:42', '上下限位检查通过', 'info'], ['14:31:18', '设备重新上线', 'info'], ['14:29:06', '测距 2 量测超时', 'warn']],
  },
  degraded: {
    label: '部分异常', tone: 'warn', heartbeat: '最近心跳 1 秒前', cloud: '已连接', stm: '在线', rssi: '−73 dBm',
    sensors: [[67, '有效', 'good', '样本 0.2 秒前'], [null, '无效', 'warn', '测距超时'], [93, '有效', 'good', '样本 0.3 秒前']],
    actuators: ['关闭', '关闭', '空闲', '上限 PB4 已触发'],
    cameras: [['采集中', 'good', '1,312'], ['未连接', 'warn', '—']],
    events: [['14:34:31', '测距 2 连续量测超时', 'warn'], ['14:34:25', '上限 PB4 触发', 'warn'], ['14:33:48', 'Hub 端口 2 相机断开', 'warn'], ['14:32:10', '相机 1 开始采集', 'info']],
  },
  offline: {
    label: '离线', tone: 'off', heartbeat: '最近心跳 38 秒前', cloud: '未连接', stm: '未知', rssi: '—',
    sensors: Array.from({length: 3}, () => [null, '已过期', 'off', '等待新样本']),
    actuators: ['未回报', '未回报', '未回报', '未回报'],
    cameras: [['状态过期', 'off', '—'], ['状态过期', 'off', '—']],
    events: [['14:36:00', '连续 12 秒未收到心跳', 'warn'], ['14:35:48', '收到最后一次设备上报', 'info'], ['14:34:31', '测距 2 连续量测超时', 'warn']],
  },
};

function badge(element, text, tone) {
  element.className = `badge ${tone}`;
  element.textContent = text;
}

function renderEvents(element, entries) {
  element.replaceChildren(...entries.map(([at, message, type]) => {
    const li = document.createElement('li');
    const time = document.createElement('time');
    time.dateTime = at;
    time.textContent = at;
    const text = document.createElement('span');
    text.textContent = message;
    if (type === 'warn') text.className = 'warn-text';
    li.append(time, text);
    return li;
  }));
}

function currentSample() {
  const state = robotLive.state;
  const t = state.telemetry || {};
  const on = Boolean(state.device_online);
  const test = t.actuator_test;
  const upper = t.upper;
  return {
    label: on ? '在线' : '离线', tone: on ? 'good' : 'off',
    heartbeat: on ? '正在接收车端状态' : '等待车端上报',
    cloud: on ? '已连接' : '离线', stm: t.stm32_online ? '在线' : '未回报',
    rssi: typeof t.rssi_dbm === 'number' ? t.rssi_dbm + ' dBm' : '—',
    sensors: [0, 1, 2].map(index => {
      const sensor = t.tof?.[index];
      if (!sensor) return [null, '未回报', 'off', '等待新样本'];
      if (!sensor.valid) return [null, '无效', 'warn', '状态码 ' + sensor.status];
      return [sensor.mm, '有效', 'good', '车端样本 ' + sensor.age_ms + ' ms'];
    }),
    encoders: on && t.stm32_online ? t.encoders : null,
    actuators: [
      upper ? (upper.mixer_output ? '已输出' : '关闭') : '未回报',
      upper ? (upper.pump_output ? '已输出' : '关闭') : '未回报',
      test ? (test.mode === 3 ? '点动中' : '空闲') : '未回报',
      test?.slide ? '有限脉冲点动' : '未回报',
    ],
    cameras: [0, 1].map(index => {
      const camera = t.cameras?.[index];
      if (!camera) return ['未回报', 'off', '—'];
      return [camera.streaming ? '采集中' : camera.present ? '已连接' : '待采集',
        camera.streaming ? 'good' : 'off', camera.frames ?? '—'];
    }),
    events: state.events || [],
  };
}

const otaPhases = {
  queued: '固件已提交，等候车端确认停止。',
  writing: '车端正在接收并校验固件。',
  rebooting: '目标主控正在重启并检查新版。',
  confirmed: '升级成功。回到远程操控页，播放画面后可重新启用。',
  failed: '升级失败。',
  expired: '任务已超时，请查看车端联网状态。',
};
let uploadingFirmware = false, otaMessage = '';
function renderOta() {
  const ota = robotLive?.state.ota;
  byId('ota-version').textContent = ota?.firmware || '无车端回报';
  byId('ota-stm32').textContent = ota?.stm32_slot ?
    '槽位 ' + (ota.stm32_slot === 1 ? 'A' : 'B') + ' · 版本序号 ' + ota.stm32_generation :
    '等待 STM32 OTA 引导程序上线';
  byId('ota-submit').disabled = uploadingFirmware || !ota?.can_upload;
  byId('ota-progress').textContent = (ota?.error ? `${otaPhases[ota.phase]} ${ota.error}` : otaPhases[ota?.phase]) ||
    (ota?.can_upload ? '已就绪' : '等待车端在线并停止操控。');
  if (otaMessage) byId('ota-progress').textContent = otaMessage;
}
byId('ota-form').addEventListener('submit', async event => {
  event.preventDefault();
  const image = byId('ota-image').files[0];
  if (uploadingFirmware || !robotLive?.state.ota?.can_upload || !image) return;
  if (!/\.bin$/i.test(image.name) || image.size < 4096 || image.size > 0x140000) {
    otaMessage = '请选择 ESP32 应用 BIN 或 STM32 OTA 包。';
    renderOta();
    return;
  }
  uploadingFirmware = true;
  otaMessage = '正在上传固件…';
  renderOta();
  try { await robotLive.uploadFirmware(image); otaMessage = ''; byId('ota-form').reset(); }
  catch (error) { otaMessage = error.message || '上传失败'; }
  finally { uploadingFirmware = false; renderOta(); }
});
byId('ota-image').addEventListener('change', () => { otaMessage = ''; renderOta(); });

function render() {
  renderOta();
  if (!robotLive) robotOperator.setScenario(byId('scenario').value);
  const sample = robotLive ? currentSample() : fixtures[byId('scenario').value];
  if (typeof renderWheelPID === "function") renderWheelPID(sample.encoders);
  badge(byId('connection'), sample.label, sample.tone);
  byId('heartbeat').textContent = sample.heartbeat;
  byId('cloud-link').textContent = sample.cloud;
  byId('stm-link').textContent = sample.stm;
  byId('rssi').textContent = sample.rssi;
  sample.sensors.forEach(([value, status, tone, age], index) => {
    document.querySelector(`[data-value="${index}"]`).textContent = value ?? '—';
    badge(document.querySelector(`[data-sensor="${index}"]`), status, tone);
    document.querySelector(`[data-age="${index}"]`).textContent = age;
  });
  const labels = ['搅拌电机 CH1', '水泵 CH2', 'ZP10S 环臂舵机', 'HU108 滑台'];
  byId('actuators').replaceChildren(...labels.map((label, i) => {
    const row = document.createElement('div');
    const name = document.createElement('dt');
    const value = document.createElement('dd');
    name.textContent = label;
    value.textContent = sample.actuators[i];
    row.append(name, value);
    return row;
  }));
  sample.cameras.forEach(([state, tone, frames], index) => {
    badge(document.querySelector(`[data-camera="${index}"]`), state, tone);
    document.querySelector(`[data-frames="${index}"]`).textContent = frames;
  });
  renderEvents(byId('latest-events'), sample.events.slice(0, 3));
  const events = byId('filter').value === 'warn' ? sample.events.filter(row => row[2] === 'warn') : sample.events;
  renderEvents(byId('all-events'), events);
}

function showPage(name) {
  const [title, subtitle] = routes[name];
  document.querySelectorAll('.page').forEach(page => { page.hidden = page.id !== name; });
  document.querySelectorAll('nav [data-page]').forEach(button => {
    if (button.dataset.page === name) button.setAttribute('aria-current', 'page');
    else button.removeAttribute('aria-current');
  });
  byId('page-title').textContent = title;
  byId('page-subtitle').textContent = subtitle;
  robotOperator.show(name);
  byId('page-title').focus();
}

function enterPreview() {
  byId('login-form').reset();
  byId('login-error').hidden = true;
  byId('login').hidden = true;
  byId('console').hidden = false;
  byId('scenario').value = 'online';
  byId('filter').value = 'all';
  render();
  showPage('overview');
}

byId('login-form').addEventListener('submit', async event => {
  event.preventDefault();
  if (robotLive) {
    const submit = event.currentTarget.querySelector('[type=submit]');
    submit.disabled = true;
    try {
      await robotLive.login(byId('username').value.trim(), byId('password').value);
      byId('operator-account').textContent = byId('username').value.trim();
      enterPreview();
    } catch (error) {
      byId('login-error').textContent = error.status ? error.message : '暂时无法连接服务器';
      byId('login-error').hidden = false;
      byId('password').value = '';
      byId('password').focus();
    } finally {
      submit.disabled = false;
    }
    return;
  }
  if (byId('username').value.trim() === 'demo' && byId('password').value === 'robot-demo') {
    enterPreview();
    return;
  }
  byId('password').value = '';
  byId('login-error').textContent = '请使用演示账号 demo 和演示密码 robot-demo。';
  byId('login-error').hidden = false;
  byId('password').focus();
});
byId('demo').addEventListener('click', enterPreview);
byId('toggle-password').addEventListener('click', event => {
  const password = byId('password');
  const show = password.type === 'password';
  password.type = show ? 'text' : 'password';
  event.currentTarget.textContent = show ? '隐藏' : '显示';
  event.currentTarget.setAttribute('aria-pressed', String(show));
});
async function leave(notify = true) {
  robotOperator.lock('已停止并锁定', false);
  if (robotLive) void robotLive.logout(notify).catch(() => {});
  else robotOperator.lock();
  byId('console').hidden = true;
  byId('login').hidden = false;
  byId('password').type = 'password';
  byId('toggle-password').textContent = '显示';
  byId('toggle-password').setAttribute('aria-pressed', 'false');
  byId('username').focus();
}
byId('logout').addEventListener('click', () => leave());
if (robotLive) {
  document.querySelector('#scenario').closest('label').hidden = true;
  document.querySelectorAll('#demo,.preview-note').forEach(element => { element.hidden = true; });
  document.querySelectorAll('.preview-tag').forEach(element => { element.textContent = '实车联调'; });
  byId('login-description').textContent = '使用服务器分配的操作员账号登录。';
  byId('username').removeAttribute('placeholder');
  byId('password').removeAttribute('placeholder');
  routes.control[1] = '实时画面、底盘与上装测试';
  byId('motion-feedback').textContent = '等待车辆上线和实时画面';
  robotLive.callbacks({
    onState() { render(); robotOperator.refresh(); },
    onFrame(url, port) { robotOperator.frame(url, port); },
    onLock(reason) { robotOperator.lock(reason, false); },
    onPause(reason) { robotOperator.pause(reason); },
    onJob(reason) { robotOperator.jobResult(reason); },
    onUnauthorized() { void leave(false); },
  });
  const submit = byId('login-form').querySelector('[type=submit]');
  submit.disabled = true;
  void robotLive.resume().then(operator => {
    if (operator) {
      byId('operator-account').textContent = operator;
      enterPreview();
    }
  }).catch(() => {
    byId('login-error').textContent = '暂时无法恢复登录状态，可重试登录。';
    byId('login-error').hidden = false;
  }).finally(() => { submit.disabled = false; });
}
document.querySelectorAll('[data-page]').forEach(button => button.addEventListener('click', () => showPage(button.dataset.page)));
byId('scenario').addEventListener('change', render);
byId('filter').addEventListener('change', render);
