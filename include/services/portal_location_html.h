#pragma once

// Inserted into both WiFiManager forms, after the latitude and longitude inputs.
inline constexpr char kPortalLocationHtml[] = R"HTML(
<section aria-label="Phone location" style="margin:1em 0">
  <button id="radar-use-gps" type="button" hidden>Use phone location</button>
  <details id="radar-location-import" open>
    <summary>Import phone location</summary>
    <p>Copy the decimal coordinates from your maps app or the
      <a href="https://www.gpscoordinates.io/" target="_blank" rel="noopener noreferrer">GPS coordinate finder</a>.
      Open the finder with internet access if the setup network is offline.</p>
    <label for="radar-coordinate-pair">Paste latitude and longitude together</label>
    <input id="radar-coordinate-pair" type="text" maxlength="100"
           placeholder="52.520000, 13.405000" autocomplete="off" spellcheck="false">
    <button id="radar-import-pair" type="button">Use coordinates</button>
  </details>
  <p id="radar-location-status" role="status"></p>
</section>
<script>
(() => {
  const lat = document.getElementById('radar_lat');
  const lon = document.getElementById('radar_lon');
  const locateButton = document.getElementById('radar-use-gps');
  const importPanel = document.getElementById('radar-location-import');
  const pair = document.getElementById('radar-coordinate-pair');
  const status = document.getElementById('radar-location-status');

  function fillCoordinates(latitude, longitude) {
    if (!Number.isFinite(latitude) || !Number.isFinite(longitude) ||
        Math.abs(latitude) > 90 || Math.abs(longitude) > 180) {
      status.textContent = 'Enter a valid latitude and longitude in decimal degrees.';
      return;
    }

    lat.value = latitude.toFixed(6);
    lon.value = longitude.toFixed(6);
    status.textContent = 'Coordinates filled in. Tap Save to set the radar center.';
  }

  function importCoordinates() {
    const text = pair.value.trim();
    const match = /^(?:geo:\s*)?([+-]?\d+(?:\.\d+)?)\s*,\s*([+-]?\d+(?:\.\d+)?)$/i.exec(text);
    if (!match) {
      status.textContent = 'Paste two decimal coordinates, e.g. 52.520000, 13.405000.';
      return;
    }
    fillCoordinates(Number(match[1]), Number(match[2]));
  }

  document.getElementById('radar-import-pair').addEventListener('click', importCoordinates);
  pair.addEventListener('keydown', (event) => {
    if (event.key === 'Enter') {
      event.preventDefault();
      importCoordinates();
    }
  });

  if (!window.isSecureContext || !navigator.geolocation) {
    return;
  }

  importPanel.open = false;
  locateButton.hidden = false;
  locateButton.addEventListener('click', () => {
    locateButton.disabled = true;
    status.textContent = 'Getting your location…';
    navigator.geolocation.getCurrentPosition(
      ({ coords }) => {
        locateButton.disabled = false;
        fillCoordinates(coords.latitude, coords.longitude);
      },
      () => {
        locateButton.disabled = false;
        importPanel.open = true;
        status.textContent = 'Could not get your location. You can paste coordinates below.';
      },
      { enableHighAccuracy: true, timeout: 15000, maximumAge: 30000 }
    );
  });
})();
</script>
)HTML";
