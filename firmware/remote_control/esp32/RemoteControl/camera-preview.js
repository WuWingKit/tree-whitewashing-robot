(() => {
  "use strict";
  const front = document.getElementById("cameraFront");
  const work = document.getElementById("cameraWork");
  const pause = document.getElementById("cameraPause");
  const image = document.getElementById("cameraImage");
  const placeholder = document.getElementById("cameraPlaceholder");
  const message = document.getElementById("cameraMessage");
  const names = ["前相机", "作业相机"];
  const frameUrl = new URL("/camera.jpg", location.href);
  frameUrl.port = "81";
  let selected = -1;
  let lease = null;
  let changing = false;
  let generation = 0;
  let sequence = null;
  let picture = null;
  let expiresAt = 0;
  let request = null;
  let timer = null;
  let expiration = null;
  let retries = 0;

  function controls() {
    front.disabled = work.disabled = changing;
    pause.disabled = changing || selected < 0;
    front.setAttribute("aria-pressed", String(selected === 0));
    work.setAttribute("aria-pressed", String(selected === 1));
  }

  function clearImage(text) {
    clearTimeout(expiration);
    if (picture) URL.revokeObjectURL(picture);
    picture = null;
    sequence = null;
    expiresAt = 0;
    image.removeAttribute("src");
    image.hidden = true;
    placeholder.hidden = false;
    placeholder.textContent = text;
  }

  function cancelFrame() {
    clearTimeout(timer);
    request?.abort();
    request = null;
  }

  async function pick(id, recover = false) {
    if (changing || selected === id) return;
    if (!recover) retries = 0;
    changing = true;
    ++generation;
    cancelFrame();
    clearImage(id < 0 ? "预览已停止" : "等待 " + names[id] + " 的画面");
    message.textContent = id < 0 ? "正在停止预览…" : "正在连接" + names[id] + "…";
    controls();
    try {
      const path = id < 0 ? "/api/camera/stop?preview=1" : "/api/camera/select?preview=1&format=0&id=" + id;
      const url = lease === null ? path : path + "&lease=" + lease;
      const result = await fetch(url, {method: "POST", cache: "no-store", signal: AbortSignal.timeout(2000)});
      const detail = await result.json().catch(() => ({}));
      if (!result.ok) {
        throw new Error(detail.error || "车端未接受预览请求");
      }
      if (id >= 0 && (!Number.isInteger(detail.lease) || detail.lease < 1))
        throw new Error("车端没有返回预览会话，请重试。");
      lease = id < 0 ? null : detail.lease;
      selected = id;
      message.textContent = id < 0 ? "选择一路摄像头即可重新预览。" : names[id] + " · 等待首帧";
    } catch (error) {
      selected = -1;
      clearImage("选择一路摄像头");
      message.textContent = error.message || "连接中断，请重试。";
    } finally {
      changing = false;
      controls();
      if (selected >= 0 && !document.hidden) fetchFrame(generation);
    }
  }

  async function fetchFrame(current) {
    const id = selected;
    if (generation !== current || id < 0 || lease === null || document.hidden || request) return;
    const controller = new AbortController();
    request = controller;
    const timeout = setTimeout(() => controller.abort(), 1450);
    let candidate = null;
    try {
      // Fetch one frame at a time. Neither retries nor image downloads share the
      // motion-control request queue on port 80.
      frameUrl.searchParams.set("id", String(id));
      frameUrl.searchParams.set("lease", String(lease));
      const started = performance.now();
      const response = await fetch(frameUrl, {cache: "no-store", signal: controller.signal});
      if (generation !== current) return;
      if (response.status === 409) {
        selected = -1;
        lease = null;
        controls();
        clearImage("预览会话已结束");
        if (retries++ < 1 && !document.hidden) {
          message.textContent = "预览过期，正在恢复原相机…";
          timer = setTimeout(() => {
            if (current === generation && !document.hidden) void pick(id, true);
          }, 350);
        } else message.textContent = "请重新选择一路摄像头。";
        return;
      }
      if (!response.ok) throw new Error(response.status === 403 ? "取图被车端拒绝（HTTP 403），请检查固件版本。" : "等待新帧（HTTP " + response.status + "）");
      const idHeader = response.headers.get("X-Frame-Seq");
      const age = Number(response.headers.get("X-Frame-Age-Ms") ?? Infinity);
      if (!idHeader || !Number.isFinite(age) || age < 0 || age > 1500) throw new Error("等待新帧");
      if (idHeader !== sequence) {
        candidate = URL.createObjectURL(await response.blob());
        const decoded = new Image();
        decoded.src = candidate;
        await Promise.race([decoded.decode(), new Promise((_, fail) => {
          if (controller.signal.aborted) fail(new Error("解码超时"));
          else controller.signal.addEventListener("abort", () => fail(new Error("解码超时")), {once:true});
        })]);
        if (generation !== current || document.hidden) return;
        const remaining = started + 2000 - age - performance.now();
        if (remaining <= 0) throw new Error("等待新帧");
        if (picture) URL.revokeObjectURL(picture);
        image.className = id === 1 ? "inverted" : "";
        image.src = picture = candidate;
        candidate = null;
        sequence = idHeader;
        retries = 0;
        expiresAt = started + 2000 - age;
        image.hidden = false;
        placeholder.hidden = true;
        const status = names[id] + " · " + decoded.naturalWidth + "×" + decoded.naturalHeight;
        if (message.textContent !== status) message.textContent = status;
        clearTimeout(expiration);
        expiration = setTimeout(() => {
          if (generation !== current) return;
          clearImage("等待 " + names[id] + " 的新画面");
          message.textContent = names[id] + " · 等待新帧";
        }, remaining);
      } else {
        await response.body?.cancel();
        if (performance.now() > expiresAt) throw new Error("等待新帧");
      }
    } catch (error) {
      if (generation === current && !document.hidden) {
        if (performance.now() > expiresAt) clearImage("等待 " + names[id] + " 的新画面");
        message.textContent = picture ? "等待新帧，当前为上一帧。" :
          error.name === "AbortError" ? "取图超时，请保持连接 TreeRobotTest 热点。" :
          error.name === "TypeError" ? "取图连接中断，请保持连接 TreeRobotTest 热点。" :
          names[id] + " · " + error.message;
      }
    } finally {
      if (candidate) URL.revokeObjectURL(candidate);
      clearTimeout(timeout);
      if (request === controller) request = null;
      if (generation === current && selected >= 0 && !document.hidden)
        timer = setTimeout(() => fetchFrame(current), 300);
    }
  }

  front.onclick = () => pick(0);
  work.onclick = () => pick(1);
  pause.onclick = () => pick(-1);
  document.addEventListener("visibilitychange", () => {
    if (document.hidden) {
      ++generation;
      cancelFrame();
      clearImage("预览已暂停");
    } else if (selected >= 0 && !changing) {
      message.textContent = names[selected] + " · 等待新帧";
      fetchFrame(generation);
    }
  });
  window.addEventListener("pagehide", () => {
    ++generation;
    cancelFrame();
    clearImage("预览已暂停");
  });
  window.addEventListener("pageshow", event => {
    if (event.persisted && selected >= 0 && !document.hidden) fetchFrame(generation);
  });
})();
