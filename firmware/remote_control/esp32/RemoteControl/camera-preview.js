(() => {
  "use strict";
  const front = document.getElementById("cameraFront");
  const work = document.getElementById("cameraWork");
  const pause = document.getElementById("cameraPause");
  const image = document.getElementById("cameraImage");
  const placeholder = document.getElementById("cameraPlaceholder");
  const message = document.getElementById("cameraMessage");
  // The single-tree page follows firmware handoffs. Only the home page
  // owns camera buttons; both pages share one decode and expiry loop.
  const video = document.getElementById("video");
  const enabled = () => !video || video.checked;
  const names = ["前相机", "作业相机"];
  const frameUrl = new URL("/camera.jpg", location.href);
  frameUrl.port = "81";
  let selected = -1;
  let lease = null;
  let changing = false, showing = false;
  let generation = 0;
  let sequence = null;
  let picture = null, pictureId = -1;
  let request = null;
  let timer = null;
  let expiration = null;

  function controls() {
    image.setAttribute("data-preview-id", String(selected));
    image.setAttribute("data-preview-lease", lease === null ? "" : String(lease));
    if (!front) return;
    front.disabled = work.disabled = changing;
    pause.disabled = changing || (selected < 0 && !picture);
    front.setAttribute("aria-pressed", String(selected === 0));
    work.setAttribute("aria-pressed", String(selected === 1));
  }

  function hold(text) {
    if (picture) image.setAttribute("data-held", "true");
    message.textContent = (picture ? "保留" + names[pictureId] + "上一帧 · " : "") + text;
  }

  function clearImage(text) {
    image.setAttribute("data-held", "false");
    clearTimeout(expiration);
    if (picture) URL.revokeObjectURL(picture);
    picture = null;
    sequence = null;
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

  async function pick(id) {
    if (changing || (selected === id && id >= 0)) return lease;
    if (id < 0 && lease === null) {
      clearImage("预览已停止"); message.textContent = ""; controls(); return null;
    }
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
      if (id >= 0) {
        image.setAttribute("data-rotation", detail.rotate_degrees === 180 ? "180" : "0");
        image.setAttribute("data-channel-order", detail.swap_rb === true ? "swap-rb" : "native");
      }
      message.textContent = id < 0 ? "选择一路摄像头即可重新预览。" : names[id] + " · 等待首帧";
    } catch (error) {
      selected = -1;
      lease = null;
      clearImage("选择一路摄像头");
      message.textContent = ["AbortError", "TimeoutError"].includes(error.name)
        ? "相机请求超时，请检查热点连接。" : error.message || "连接中断，请重试。";
      if (!front) throw Error(message.textContent);
    } finally {
      changing = false;
      controls();
      showing = enabled();
      if (selected >= 0 && !document.hidden) fetchFrame(generation);
    }
    return lease;
  }

  // Do not issue a select command on an automatic front -> work transition.
  function follow(id, key) {
    if (changing || !key || (id !== 0 && id !== 1)) return;
    if (selected === id && lease === key && showing === enabled()) return;
    ++generation;
    cancelFrame();
    clearTimeout(expiration);
    if (picture && enabled()) {
      sequence = null;
      hold("等待" + names[id]);
    } else clearImage("等待 " + names[id] + " 的画面");
    selected = id; lease = key;
    controls();
    showing = enabled();
    if (showing) fetchFrame(generation);
  }

  async function fetchFrame(current) {
    const id = selected;
    if (!enabled() || generation !== current || id < 0 || lease === null || document.hidden || request) return;
    const controller = new AbortController();
    request = controller;
    const timeout = setTimeout(() => controller.abort(), 1450);
    let candidate = null;
    try {
      // Fetch one frame at a time. Neither retries nor image downloads share the
      // motion-control request queue on port 80.
      frameUrl.searchParams.set("id", String(id));
      frameUrl.searchParams.set("lease", String(lease));
      if (sequence !== null && pictureId === id) frameUrl.searchParams.set("after", String(sequence));
      else frameUrl.searchParams.delete("after");
      const started = performance.now();
      const response = await fetch(frameUrl, {cache: "no-store", signal: controller.signal});
      if (generation !== current) return;
      if (response.status === 204) return; // Duplicate. Leave the old frame's expiry timer alone.
      if (response.status === 409) {
        selected = -1;
        lease = null;
        controls();
        clearTimeout(expiration);
        hold("预览会话已结束，请重新选择一路摄像头。");
        return;
      }
      if (!response.ok) throw new Error(response.status === 403 ? "取图被车端拒绝（HTTP 403），请检查固件版本。" : "等待新帧（HTTP " + response.status + "）");
      const idHeader = response.headers.get("X-Frame-Seq");
      const age = Number(response.headers.get("X-Frame-Age-Ms") ?? Infinity);
      if (!idHeader || !/^\d+$/.test(idHeader) || !Number.isFinite(age) || age < 0) throw new Error("等待新帧");
      if (sequence === null || ((Number(idHeader) - sequence) | 0) > 0) {
        candidate = URL.createObjectURL(await response.blob());
        const decoded = new Image();
        decoded.src = candidate;
        await decoded.decode();
        if (generation !== current || document.hidden) return;
        const remaining = started + 2000 - age - performance.now();
        const previous = picture;
        image.src = picture = candidate;
        if (previous) URL.revokeObjectURL(previous);
        candidate = null;
        sequence = Number(idHeader);
        image.setAttribute("data-held", "false");
        pictureId = id;
        // A passive sink only. Capture does not issue requests or own the lease.
        try {
          globalThis.treeFilm?.frame(decoded, id, sequence, age,
            image.getAttribute("data-rotation")==="180",
            image.getAttribute("data-channel-order")==="swap-rb");
        } catch { /* An encoder fault must not stop the preview. */ }
        image.hidden = false;
        placeholder.hidden = true;
        const status = names[id] + " · " + decoded.naturalWidth + "×" + decoded.naturalHeight;
        if (message.textContent !== status) message.textContent = status;
        clearTimeout(expiration);
        expiration = setTimeout(() => {
          if (generation !== current) return;
          hold(names[id] + " · 等待新帧");
        }, Math.max(0, remaining));
      } else {
        await response.body?.cancel();
      }
    } catch (error) {
      if (generation === current && !document.hidden) {
        if (picture) {
          hold(names[id] + " · 等待新帧" + (String(error.message).includes("403") ? "（HTTP 403）" : ""));
          return;
        }
        message.textContent =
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

  if (front) {
    front.onclick = () => pick(0);
    work.onclick = () => pick(1);
    pause.onclick = () => pick(-1);
  } else {
    globalThis.cameraPreview = {select:pick, follow, get key(){return lease;}};
  }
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
