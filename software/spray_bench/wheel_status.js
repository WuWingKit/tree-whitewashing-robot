function renderWheelPID(sample) {
  const mode = sample?.reported === false ? null : sample?.mode;
  const names = ['开环 PWM', '仅测速', 'PID 闭环'];
  const online = Number.isInteger(mode) && mode >= 0 && mode < names.length;
  const mask = online && Number.isInteger(sample.fault_mask) && sample.fault_mask >= 0 && sample.fault_mask <= 15 ? sample.fault_mask : 0;
  const modes = document.querySelectorAll("[data-pid-mode]");
  for (const value of modes) {
    value.textContent = online ? names[mode] + (mask ? " · 反馈故障" : "") : "等待 STM32 反馈";
  }
  for (const value of document.querySelectorAll("[data-pid-wheel]")) {
    const i = Number(value.dataset.pidWheel);
    const raw = sample?.cps?.[i];
    value.textContent = online && mode > 0 && Number.isInteger(raw)
      ? String(raw) + ((mask & (1 << i)) ? " · 故障" : "") : "—";
  }
}
