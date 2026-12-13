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

  function stop(notify = true) {
    ++generation;
    grant = seq = 0;
    desired = neutral;
    paused = false;
    job = hold = undefined;
    armDeadline = 0;
    armConfirmed = false;
    awaitingJob = null;
    dirty = false;
    if (notify && active) {
      fetch(root + '/operator/stop', {method: 'POST', keepalive: true, cache: 'no-store'}).catch(() => {});
    }
  }

  function trip(reason) {
    stop();
    onLock(reason);
  }

  async function send() {
    if (!grant || inFlight) return;
    if (!armConfirmed && performance.now() >= armDeadline) {
      trip('未收到车端启用确认，已锁定。请重新启用。');
      return;
    }
    if (awaitingJob && performance.now() >= awaitingJob.until) {
      awaitingJob = null;
      onJob('点动确认超时，请先观察机构是否已动作。');
    }
    if (document.hidden) {
      trip('遥控页已离开前台，已停车并锁定。');
      return;
    }
    const now = performance.now();
    const statusAge = now - lastState;
    const videoAge = lastFrame === null ? Infinity : now - lastFrame;
    if (statusAge >= VIEW_RECOVERY_MS || videoAge >= VIEW_RECOVERY_MS) {
      trip(statusAge >= VIEW_RECOVERY_MS ? '浏览器持续未收到车辆状态，已停车并锁定。'
        : '浏览器持续未显示新相机画面，已停车并锁定。');
      return;
    }
    const needsPause = statusAge >= STATUS_FRESH_MS || videoAge >= VIDEO_FRESH_MS;
    if (needsPause !== paused) {
      paused = needsPause;
      desired = neutral;
      job = hold = undefined;
      awaitingJob = null;
      onPause(paused ? (statusAge >= STATUS_FRESH_MS ? '网页状态更新延迟，已暂停操作。'
        : '浏览器画面更新延迟，已暂停操作。') : '画面和状态已恢复，请重新按下操作键。');
    }
    dirty = false;
    inFlight = true;
    const stamp = generation;
    const command = {grant, seq: ++seq, ...desired, job, hold, cancel_job: paused};
    job = undefined;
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
          trip(blocker === 'camera_stale' ? '服务器已收不到新相机帧，已停车并锁定。'
            : blocker === 'command_offline' || blocker === 'telemetry_offline' ? '车辆与云端通信超时，已停车并锁定。'
            : '车端已退出操控，已锁定。请重新启用。');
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

  function clearVideo() {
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
        if (performance.now() - frameTime >= VIDEO_FRESH_MS) return;
        const previous = videoURL;
        videoURL = next;
        lastFrame = frameTime;
        frameId = receivedId || '';
        onFrame(next, port);
        if (previous) URL.revokeObjectURL(previous);
      } finally {
        if (videoURL !== next) URL.revokeObjectURL(next);
      }
    } catch {
      // Keep the frame timestamp so a missed fetch can pause before it locks.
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
      ++cameraGeneration;
      clearVideo();
    } else if (active && playingVideo) void refreshCamera().then(updateVideo);
  });

  return {
    get state() { return state; },
    get granted() { return Boolean(grant); },
    get vehicleConfirmed() { return armConfirmed; },
    get paused() { return paused; },
    get playingVideo() { return playingVideo; },
    get hasState() { return lastState > 0 && performance.now() - lastState < STATUS_FRESH_MS; },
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
      const response = await (await request('/operator/arm', {})).json();
      if (generation !== stamp) { stop(); return false; }
      grant = response.grant;
      seq = 0;
      armDeadline = performance.now() + 2500;
      armConfirmed = false;
      void send();
      return true;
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
      if (enabled) void refreshCamera().then(updateVideo);
    },
    stop,
  };
})();
