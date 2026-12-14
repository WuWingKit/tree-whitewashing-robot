(() => {
  "use strict";
  const image = document.getElementById("cameraImage");
  const info = document.getElementById("visionInfo");
  const result = document.getElementById("visionResult");
  let state = null, busy = false, freshAt = 0;
  function render() {
    const live = state && performance.now() - freshAt < 1800;
    const work = image.getAttribute("data-preview-id") === "1";
    const visible = work && !image.hidden;
    const valid = live && visible && state.local_preview && state.local_camera === 1 && state.fresh && state.exact && !state.ambiguous;
    const aligned = !!(valid && state.centered);
    result.setAttribute("data-aligned", String(aligned));
    if (!live) {
      result.textContent = state ? "状态已过期，等待重新连接" : "等待识别状态";
      info.textContent = "请先选择作业相机。本版只显示提示，不自动停车。";
    } else if (!state.available) {
      result.textContent = "识别服务未就绪"; info.textContent = "请检查固件状态。";
    } else if (!visible || !state.local_preview || state.local_camera !== 1) {
      result.textContent = "等待作业相机画面"; info.textContent = "请选择作业相机查看棕色目标、轮廓和画面中线。";
    } else if (!state.fresh || state.ambiguous) {
      result.textContent = state.ambiguous ? "多个候选目标 · 暂不判定对齐" : "未找到有效目标 · 暂不判定对齐";
      info.textContent = "仅显示识别和对齐提示，不自动停车。";
    } else if (!state.exact) {
      result.textContent = "左右边界不可靠 · 暂不判定对齐";
      info.textContent = "顶部和底部可以出画；需要左右边界支持水平中心判断。";
    } else {
      result.textContent = aligned ? "已对齐 · 中线变绿（仅提示）" : `尚未对齐 · 连续有效帧 ${state.streak}/${state.required_frames}`;
      info.textContent = `目标中心 ${state.center_x.toFixed(1)} px / 画面中心 ${state.frame_center_x.toFixed(1)} px · 偏差 ${state.error_px > 0 ? "+" : ""}${state.error_px.toFixed(1)} px · 容差 ±${state.band_permille / 10}%画宽`;
    }
  }
  async function poll() {
    render();
    if (busy || document.hidden) return;
    busy = true;
    try {
      const response = await fetch("/api/vision/status", {cache: "no-store", signal: AbortSignal.timeout(900)});
      if (!response.ok) throw Error("status");
      state = await response.json(); freshAt = performance.now(); render();
    } catch (_) { render(); } finally { busy = false; }
  }
  setInterval(poll, 700); poll();
})();
