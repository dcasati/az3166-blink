function sensorText(sensor, key, unit) {
  if (!sensor) return '--';
  if (sensor.error) return 'error ' + sensor.error;
  var value = sensor[key];
  if (value === undefined) return '--';
  return (Array.isArray(value) ? value.join(', ') : value) + unit;
}

function fetchSensors() {
  if (document.hidden || !$('p-home').classList.contains('vis')) return;
  var x = new XMLHttpRequest();
  x.open('GET', '/cgi-bin/sensors');
  x.timeout = 8000;
  x.onload = function () {
    var d;
    try { d = JSON.parse(x.responseText); } catch (e) { d = {}; }
    if (x.status !== 200 || d.error) {
      $('sn-time').textContent = d.error || ('HTTP ' + x.status);
      return;
    }
    $('sn-temp').textContent = sensorText(d.hts221, 'temperature_c', ' \u00b0C');
    $('sn-hum').textContent = sensorText(d.hts221, 'humidity_pct', ' %RH');
    $('sn-pres').textContent = sensorText(d.lps22hb, 'pressure_hpa', ' hPa');
    $('sn-ptemp').textContent = sensorText(d.lps22hb, 'temperature_c', ' \u00b0C');
    $('sn-accel').textContent = sensorText(d.lsm6dsl, 'accel_g', ' g');
    $('sn-gyro').textContent = sensorText(d.lsm6dsl, 'gyro_dps', ' dps');
    $('sn-mag').textContent = sensorText(d.lis2mdl, 'magnetic_ut', ' \u00b5T');
    $('sn-time').textContent = new Date().toLocaleTimeString();
  };
  x.onerror = x.ontimeout = function () {
    $('sn-time').textContent = 'unavailable';
  };
  x.send();
}
