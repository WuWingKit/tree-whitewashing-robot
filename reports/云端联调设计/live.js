'use strict';

const robotLive = (() => {
  if (document.documentElement.dataset.live !== 'true') return null;
  const root = '/api/v1';
  const STATUS_FRESH_MS = 900, VIDEO_FRESH_MS = 1300, VIEW_RECOVERY_MS = 3000;
  const neutral = {left: 0, right: 0, mixer: 0, pump: 0};
  let state = {}, active = false, grant = 0, seq = 0, generation = 0;
  let inFlight = false, job, hold, dirty = false, lastState = 0;
  let armDeadline = 0, armConfirmed = false, awaitingJob = null;
  let desired = neutral, paused = false;
  let currentPort = 0, videoURL, cameraGeneration = 0, lastFrame = null, frameId = '', frameRequest = false;
  let playingVideo = false;
  let onState = () => {}, onFrame = () => {}, onLock = () => {}, onPause = () => {}, onJob = () => {}, onUnauthorized = () => {};

  // Bind each grant to a single transport. A reconnected socket never resumes motion.
  let sentOutput = false;
  let socket, link = '', bound = '', lastAck = 0, serverStamp = 0, retryAfter = 0, ackSeq = 0;
  const causes = {
    input_timeout:'网页续约超时', input_stale:'指令过期', vehicle_rejected:'车端拒绝本次授权',
    device_disconnected:'车端控制连接中断', operator_disconnected:'浏览器控制连接中断',
    device_reboot:'车端重启', camera_stale:'相机帧过期', lan_control:'局域网正在使用',
    stm32_offline:'STM32 离线', telemetry_offline:'遥测超时', command_offline:'车端控制通道超时',
    window_blur:'窗口失焦', page_hidden:'页面转到后台', page_exit:'离开页面', view_change:'切换功能页',
    manual_stop:'手动锁定', operator_timeout:'浏览器控制确认超时', browser_status_timeout:'浏览器状态超时',
    confirmation_lost:'车端确认丢失', arm_timeout:'启用确认超时', operator_error:'浏览器指令异常',
    session_expired:'登录已过期', estop:'急停触发'
  };
  function closeLink() {
    const old = socket;
    socket = undefined;
    link = '';
    if (old) old.close();
  }
  function maintainLink() {
    if (!active || document.hidden || !state.ws_available ||
        typeof WebSocket === 'undefined') return;
    if (socket) {
      if (!grant && socket.readyState === 1) socket.send('ping');
      return;
    }
    if (grant || performance.now() < retryAfter) return;
    let current;
    try { current = new WebSocket('wss://' + location.host + root + '/ws/operator'); }
    catch { retryAfter = performance.now() + 10000; return; }
    socket = current;
    current.onclose = () => {
      if (socket !== current) return;
      socket = undefined;
      link = '';
      retryAfter = performance.now() + 3000;
      if (grant && bound) trip('控制连接中断，已锁定。恢复后请重新启用。', 'operator_disconnected');
    };
    current.onmessage = event => {
      if (socket !== current || event.data === 'pong') return;
      let a;
      try { a = JSON.parse(event.data); } catch { current.close(); return; }
      if (a.link) { link = a.link; return; }
      if (!bound || a.grant !== grant || a.seq <= ackSeq || a.seq > seq) return;
      lastAck = performance.now();
      ackSeq = a.seq;
      serverStamp = a.stamp;
      if (a.code === 202) awaitingJob = {id: a.seq, until: lastAck + 2000};
      else if (a.code === 422) {
        hold = undefined;
        onJob(a.error);
      } else if (a.code !== 204) trip(causes[a.reason] || a.error || '控制确认异常，请重新启用。');
    };
  }
  setInterval(maintainLink, 1600);

  async function request(path, body, timeout = 800) {
    const options = {cache: 'no-store', signal: AbortSignal.timeout(timeout)};
    if (body !== undefined) {
      options.method = 'POST';
      const binary = body instanceof Blob;
      options.headers = {'Content-Type': binary ? 'application/octet-stream' : 'application/json'};
      options.body = binary ? body : JSON.stringify(body);
    }
    const response = await fetch(root + path, options);
    if (!response.ok) {
      const details = await response.json().catch(() => ({}));
      const error = new Error(details.error || '服务器请求失败');
      error.status = response.status;
      throw error;
    }
    return response;
  }

  function stop(notify = true, reason = 'manual_stop', expected = grant) {
    ++generation;
    grant = seq = 0;
    bound = '';
    desired = neutral;
    paused = false;
    job = hold = undefined;
    armDeadline = 0;
    armConfirmed = false;
    awaitingJob = null;
    dirty = false;
    if (notify && active && expected) {
      fetch(root + '/operator/stop', {method: 'POST', headers:{'Content-Type':'application/json'},
        body: JSON.stringify({grant:expected, reason}), keepalive: true, cache: 'no-store'}).catch(() => {});
    }
  }

  function trip(reason, code = 'operator_error') {
    stop(true, code);
    onLock(reason);
  }

  async function send() {
    if (!grant || inFlight) return;
    if (!armConfirmed && performance.now() >= armDeadline) {
      trip('未收到车端启用确认，已锁定。请重新启用。', 'arm_timeout');
      return;
    }
    if (awaitingJob && performance.now() >= awaitingJob.until) {
      awaitingJob = null;
      onJob('点动确认超时，请先观察机构是否已动作。');
    }
    if (document.hidden) {
      trip('遥控页已离开前台，已停车并锁定。', 'page_hidden');
      return;
    }
    const now = performance.now();
    const statusAge = now - lastState;
    if (statusAge >= VIEW_RECOVERY_MS) {
      trip('浏览器持续未收到车辆状态，已停车并锁定。', 'browser_status_timeout');
      return;
    }
    const needsPause = statusAge >= STATUS_FRESH_MS;
    if (needsPause !== paused) {
      paused = needsPause;
      desired = neutral;
      job = hold = undefined;
      awaitingJob = null;
      onPause(paused ? '网页状态更新延迟，已暂停操作。' : '状态已恢复，请重新按下操作键。');
    }
    dirty = false;
    const stamp = generation;
    const command = {grant, seq: ++seq, ...desired, job, hold, cancel_job: paused};
    job = undefined;
    if (bound) {
      // Only the neutral handshake may wait through network jitter. Do not
      // replay motion or alter the server's 250 ms moving deadline.
      const output = command.left || command.right || command.mixer || command.pump || command.hold || command.job;
      if (output && !ackSeq) { trip('控制链路尚未确认，已锁定。','operator_timeout'); return; }
      if (output) sentOutput = true;
      const handshake = !sentOutput && !ackSeq;
      // Send key-up immediately even when the previous acknowledgement is in transit.
      if (!socket || socket.readyState !== 1 || link !== bound || socket.bufferedAmount > 512 ||
          now - lastAck > (handshake ? 750 : 300) || seq - ackSeq > (handshake ? 13 : 8)) {
        trip('控制通道积压或应答超时，已停车锁定。', 'operator_timeout');
        closeLink();
        return;
      }
      try { socket.send(JSON.stringify({...command, stamp:serverStamp})); }
      catch { closeLink(); trip('控制连接中断，已锁定。'); }
      return;
    }
    inFlight = true;
    try {
      const response = await request('/operator/command', command);
      if (command.job && stamp === generation) {
        const result = await response.json();
        if (stamp === generation) awaitingJob = {id: result.jog_id, until: performance.now() + 2000};
      }
    } catch (error) {
      if (stamp === generation) {
        if ((command.job || command.hold) && error.status === 422) {
          hold = undefined;
          onJob(error.message);
        }
        else trip(error.status === 409 ? '操控租约已失效，请重新启用' : '操控链路超时，已锁定');
      }
    } finally {
      inFlight = false;
      if (dirty) void send();
    }
  }

  let readingState = false;
  async function readState() {
    if (!active || readingState || document.hidden) return;
    readingState = true;
    const stampGrant = grant;
    try {
      const next = await (await request('/state', undefined, 1300)).json();
      if (!active) return;
      state = next;
      lastState = performance.now();
      // Ignore a status request started before the browser got this grant.
      if (grant && stampGrant === grant) {
        if (!next.lease_owned || !next.control_ready || (armConfirmed && !next.vehicle_confirmed)) {
          const blocker = next.control_blocker;
          trip(blocker === 'command_offline' || blocker === 'telemetry_offline' ? '车辆与云端通信超时，已停车并锁定。'
            : (causes[blocker || next.last_lock?.reason] || '车端已退出操控') + '，已锁定。请重新启用。', 'confirmation_lost');
        } else {
          armConfirmed = next.vehicle_confirmed;
          if (awaitingJob && next.jog?.id === awaitingJob.id && next.jog.phase !== 'pending') {
            const phase = next.jog.phase;
            awaitingJob = null;
            onJob(phase === 'confirmed' ? 'STM32 已确认收到点动指令。'
              : phase === 'rejected' ? '车端拒绝点动，请先停稳底盘和上装。' : '未收到点动确认，请先观察机构是否已动作。');
          }
        }
      }
      onState(state);
    } catch (error) {
      if (error.status === 401 && active) onUnauthorized();
    } finally {
      readingState = false;
    }
  }

  let staleTimer;
  function clearVideo() {
    clearTimeout(staleTimer);
    lastFrame = null;
    frameId = '';
    onFrame('');
    if (videoURL) URL.revokeObjectURL(videoURL);
    videoURL = undefined;
  }

  async function updateVideo() {
    if (!active || !playingVideo || !currentPort || document.hidden || frameRequest) return;
    const stamp = cameraGeneration;
    const port = currentPort;
    frameRequest = true;
    try {
      const started = performance.now();
      const query = frameId ? '?after=' + encodeURIComponent(frameId) : '';
      const response = await request('/frame/' + port + query, undefined, 1000);
      if (response.status === 204) return;
      const receivedId = response.headers.get('X-Robot-Frame-Id');
      const reportedAge = response.headers.get('X-Robot-Frame-Age-Ms');
      if (!receivedId || receivedId===frameId || reportedAge===null) return;
      const age = Number(reportedAge);
      if (!Number.isFinite(age) || age<0) return;
      const blob = await response.blob();
      if (stamp !== cameraGeneration) return;
      const next = URL.createObjectURL(blob);
      try {
        const decoder = new Image();
        decoder.src = next;
        let expiry;
        try {
          await Promise.race([decoder.decode(), new Promise((_, fail) => {
            expiry = setTimeout(() => fail(new Error('解码超时')), 650);
          })]);
        } finally { clearTimeout(expiry); }
        if (stamp !== cameraGeneration) return;
        // Include server frame age, network transit and decode time.
        const frameTime = started - age;
        // A delayed frame may replace an older picture but never signals live video.
        if (lastFrame !== null && frameTime <= lastFrame) return;
        const previous = videoURL;
        videoURL = next;
        lastFrame = frameTime;
        frameId = receivedId || '';
        onFrame(next, port);
        clearTimeout(staleTimer);
        const remaining = VIDEO_FRESH_MS - (performance.now() - frameTime);
        if (remaining > 0) staleTimer = setTimeout(() => {
          if (stamp === cameraGeneration && next === videoURL) onState(state);
        }, Math.ceil(remaining) + 1);
        if (previous) URL.revokeObjectURL(previous);
      } finally {
        if (videoURL !== next) URL.revokeObjectURL(next);
      }
    } catch {
      // Age out the image separately from the control heartbeat.
    } finally {
      frameRequest = false;
    }
  }

  let renewing = false;
  async function refreshCamera() {
    if (renewing) return;
    if (active && playingVideo && currentPort && !document.hidden) {
      renewing = true;
      const rev = cameraGeneration;
      try { await request('/camera', {port: currentPort}); }
      catch (error) { if (error.status === 401 && active) onUnauthorized(); }
      finally {
        renewing = false;
        if (rev !== cameraGeneration) void refreshCamera();
      }
    }
  }

  setInterval(readState, 260);
  setInterval(send, 65);
  setInterval(updateVideo, 150);
  // The server expires an idle selection after 5 s. Allow two missed renewals.
  setInterval(refreshCamera, 1400);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) {
      if (grant) trip('遥控页已离开前台，已停车并锁定。', 'page_hidden');
      closeLink();
      ++cameraGeneration;
      clearVideo();
    } else if (active && playingVideo) void refreshCamera().then(updateVideo);
  });

  return {
    get state() { return state; },
    get lockReason() { return causes[state.last_lock?.reason] || state.last_lock?.reason; },
    get transport() { return (grant ? bound : link) ? 'WSS' : 'HTTPS'; },
    get granted() { return Boolean(grant); },
    get vehicleConfirmed() { return armConfirmed && (!bound || ackSeq > 0); },
    get paused() { return paused; },
    get playingVideo() { return playingVideo; },
    get hasState() { return lastState > 0 && performance.now() - lastState < STATUS_FRESH_MS; },
    get hasPicture() { return Boolean(videoURL); },
    get hasVideo() { return lastFrame !== null && performance.now() - lastFrame < VIDEO_FRESH_MS; },
    callbacks(callbacks) {
      ({onState, onFrame, onLock, onPause, onJob, onUnauthorized} = callbacks);
    },
    async login(username, password) {
      await request('/login', {username, password}, 3000);
      active = true;
      void readState();
    },
    async resume() {
      try {
        state = await (await request('/state', undefined, 1300)).json();
        lastState = performance.now();
        active = true;
        return state.operator;
      } catch (error) {
        if (error.status !== 401) throw error;
        return null;
      }
    },
    async logout(notify = true) {
      stop(notify);
      active = false;
      closeLink();
      state = {};
      lastState = 0;
      currentPort = 0;
      playingVideo = false;
      ++cameraGeneration;
      clearVideo();
      if (notify) await request('/logout', {}, 1800);
    },
    async arm() {
      const stamp = ++generation;
      const wire = link;
      const response = await (await request('/operator/arm', wire ? {link: wire} : {})).json();
      if (wire && link !== wire) { stop(true, 'operator_disconnected', response.grant); return false; }
      bound = wire;
      sentOutput = false;
      ackSeq = 0;
      lastAck = performance.now();
      serverStamp = response.stamp;
      if (generation !== stamp) { stop(true, 'manual_stop', response.grant); return false; }
      grant = response.grant;
      seq = 0;
      armDeadline = performance.now() + 2500;
      armConfirmed = false;
      void send();
      return true;
    },
    async setMixer(on, rev) {
      await request('/operator/mixer', {on,rev}, 1800);
      void readState();
    },
    async uploadFirmware(image) {
      await request('/operator/ota', image, 30000);
      void readState();
    },
    controls(next, task, slideHold) {
      if (paused) return;
      const changed = Object.keys(next).some(key => next[key] !== desired[key]) || hold !== slideHold;
      desired = next;
      hold = slideHold;
      if (task) job = task;
      if (changed || task) {
        dirty = true;
        void send();
      }
    },
    camera(port) {
      if (port === currentPort) return;
      currentPort = port;
      if (!port) playingVideo = false;
      ++cameraGeneration;
      clearVideo();
      if (playingVideo) void refreshCamera().then(updateVideo);
    },
    playVideo(enabled) {
      if (!currentPort || playingVideo === enabled) return;
      playingVideo = enabled;
      ++cameraGeneration;
      clearVideo();
      if (enabled) {
        maintainLink();
        void refreshCamera().then(updateVideo);
      } else {
      }
    },
    stop,
  };
})();
