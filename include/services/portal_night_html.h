#pragma once

constexpr char kPortalNightPreviewHtml[] = R"HTML(
  <output id="night-brightness-value" for="night_brightness"></output>
  <button id="night-preview" type="button">Preview on display</button>
  <p>Moving the slider previews the brightness on the display for 10 seconds. Use Save to keep your settings.</p>
  <p id="night-preview-status" role="status"></p>
</fieldset>
<script>
(() => {
  const slider = document.getElementById('night_brightness');
  const value = document.getElementById('night-brightness-value');
  const status = document.getElementById('night-preview-status');
  let pending = null;
  let timer = 0;
  let sending = false;
  let active = false;
  let leaving = false;

  function preview(body, keepalive = false) {
    return fetch('/night-preview', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body,
      keepalive
    });
  }

  function schedule() {
    if (!leaving && !sending && !timer && pending !== null) {
      timer = setTimeout(sendLatest, 70);
    }
  }

  async function sendLatest() {
    timer = 0;
    const level = pending;
    pending = null;
    sending = true;
    try {
      const response = await preview(level);
      status.textContent = response.ok ? '' : 'The display could not preview this value.';
    } catch (error) {
      status.textContent = 'The preview could not reach the radar.';
    } finally {
      sending = false;
      schedule();
    }
  }

  function queuePreview() {
    value.textContent = slider.value + ' / 255';
    pending = slider.value;
    active = true;
    schedule();
  }

  function stopPreview() {
    leaving = true;
    clearTimeout(timer);
    timer = 0;
    pending = null;
    if (active) {
      active = false;
      preview('null', true).catch(() => {});
    }
  }

  value.textContent = slider.value + ' / 255';
  slider.addEventListener('input', queuePreview);
  document.getElementById('night-preview').addEventListener('click', queuePreview);
  slider.form.addEventListener('submit', stopPreview);
  window.addEventListener('pagehide', stopPreview);
  window.addEventListener('pageshow', () => { leaving = false; });
})();
</script>
)HTML";
