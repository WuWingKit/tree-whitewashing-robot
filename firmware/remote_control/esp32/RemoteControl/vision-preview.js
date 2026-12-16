(() => {
  "use strict";
  const image = document.getElementById("cameraImage");
  const info = document.getElementById("visionInfo");
  const result = document.getElementById("visionResult");
  let state = null, busy = false, freshAt = 0;
  function render() {
    const live = state && performance.now() - freshAt < 1800;
    const work = image.getAttribute("data-preview-id") === "1";
    const front = image.getAttribute("data-preview-id") === "0";
    const visible = (work || front) && !image.hidden;
    const held = image.getAttribute("data-held") === "true";
    const valid = !held && live && visible && work && state.local_preview && state.local_camera === 1 && state.camera === 2 && state.fresh && state.exact && !state.ambiguous;
    const aligned = !!(valid && state.centered);
    result.setAttribute("data-aligned", String(aligned));
    if (held) {
      result.textContent = "画面暂未更新"; info.textContent = "保留的画面仅供查看。";
    } else if (!live) {
      result.textContent = state ? "状态已过期，等待重新连接" : "等待识别状态";
      info.textContent = "选择前相机或作业相机查看同一棕色目标。仅作业相机显示中线。";
    } else if (!state.available) {
      result.textContent = "识别服务未就绪"; info.textContent = "请检查固件状态。";
    } else if (!visible || !state.local_preview || state.local_camera !== (front ? 0 : 1) || state.camera !== (front ? 1 : 2)) {
      result.textContent = "等待所选相机的新识别结果"; info.textContent = "两路相机使用同一目标色域，切换时清除旧结果。";
    } else if (state.expired) {
      result.textContent = "等待新识别帧"; info.textContent = "上一帧已过期，暂不判定对齐。";
    } else if (front) {
      result.textContent = state.ambiguous ? "前相机 · 多个候选目标" : state.detected ? "前相机 · 已识别棕色目标" : "前相机 · 未找到有效目标";
      info.textContent = "绿框和轮廓标记当前可见目标，白色十字标记中心；前相机不显示中线或判定对齐。";
    } else if (state.detected && !state.ambiguous && (!state.exact || !state.fresh)) {
      result.textContent = "左右边界不可靠 · 暂不判定对齐";
      info.textContent = "请露出左右边界，顶部和底部可出画。";
    } else if (!state.fresh || state.ambiguous) {
      result.textContent = state.ambiguous ? "多个候选目标 · 暂不判定对齐" : "未找到有效目标 · 暂不判定对齐";
      info.textContent = "请确认画面中只有一根棕色管，左右边缘清晰。";
    } else if (!state.exact) {
      result.textContent = "左右边界不可靠 · 暂不判定对齐";
      info.textContent = "顶部和底部可以出画；需要左右边界支持水平中心判断。";
    } else {
      result.textContent = aligned ? "已对齐 · 中线变绿（仅提示）" : `尚未对齐 · 连续有效帧 ${state.streak}/${state.required_frames}`;
      info.textContent = `目标中心 ${state.center_x.toFixed(1)} px / 画面中线 ${state.reference_x.toFixed(1)} px · 偏差 ${state.error_px > 0 ? "+" : ""}${state.error_px.toFixed(1)} px · 容差 ±${state.band_permille / 10}%画宽`;
    }
  }
  async function read(id, key) {
    const query = key ? "?id=" + id + "&lease=" + key : "";
    const response = await fetch("/api/vision/status" + query, {cache:"no-store", signal:AbortSignal.timeout(900)});
    if (!response.ok) throw Object.assign(Error("识别状态读取失败"), {status:response.status});
    const v = await response.json();
    // Firmware reports capture age. HTTP latency is not a second camera clock.
    if (key) v.expired = !Number.isFinite(v.source_age_ms) || v.source_age_ms < 0 || v.source_age_ms >= 2000;
    return v;
  }
  function present(value) {
    state = value; freshAt = performance.now(); render();
  }
  if (document.getElementById("video")) {
    globalThis.visionPreview = {read, present, render};
    return;
  }
  async function poll() {
    render();
    if (busy || document.hidden) return;
    busy = true;
    try {
      present(await read());
    } catch (_) { render(); } finally { busy = false; }
  }
  setInterval(poll, 700); poll();
})();
