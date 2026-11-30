function requestJSON(url, method, body, success) {
  var request = new XMLHttpRequest();
  request.open(method, url);
  request.timeout = 20000;
  request.onload = function () {
    try {
      var data = JSON.parse(request.responseText);
      if (request.status !== 200 || data.error) {
        throw new Error(data.error || ('HTTP ' + request.status));
      }
      success(data);
    } catch (error) { toast(error.message, true); }
  };
  request.onerror = request.ontimeout = function () {
    toast('Device request failed or timed out', true);
  };
  request.send(body);
}
function fetchFiles() {
  requestJSON('/cgi-bin/files', 'GET', null, function (data) {
    if (!Array.isArray(data.files)) { toast('Invalid file listing', true); return; }
    renderFiles(data.files);
  });
}
function renderFiles(files) {
  var list = $('fm-list');
  list.replaceChildren();
  if (!files.length) {
    var empty = document.createElement('div');
    empty.className = 'fm-empty';
    empty.textContent = 'No files in /home/operator';
    list.appendChild(empty);
  }
  files.forEach(function (file) {
    var row = document.createElement('div');
    row.className = 'fm-item';
    var name = document.createElement('span');
    name.className = 'name';
    name.textContent = file.name;
    var size = document.createElement('span');
    size.className = 'sz';
    size.textContent = file.size === null ? '?' : String(file.size);
    var actions = document.createElement('span');
    actions.className = 'acts';
    if (/^[A-Za-z0-9_-][A-Za-z0-9._-]*\.nsh$/.test(file.name) && file.name.length <= 63) {
      var run = document.createElement('button');
      run.textContent = 'Run';
      run.addEventListener('click', function () { runScript(file.name); });
      actions.appendChild(run);
    }
    var remove = document.createElement('button');
    remove.textContent = 'Del';
    remove.addEventListener('click', function () { deleteFile(file.name); });
    actions.appendChild(remove);
    row.append(name, size, actions);
    list.appendChild(row);
  });
}
function uploadFile(file) {
  if (!file) return;
  if (file.size > 30 * 1024) {
    toast('Browser file limit: 30 KiB (32 KiB including multipart headers)', true);
    return;
  }
  var form = new FormData();
  form.append('file', file);
  requestJSON('/cgi-bin/upload', 'POST', form, function (data) {
    if (!data.ok) { toast('Upload was not confirmed', true); return; }
    toast('Saved ' + data.name);
    fetchFiles();
  });
}
function deleteFile(name) {
  if (!confirm('Delete ' + name + '?')) return;
  requestJSON('/cgi-bin/files?action=delete&name=' + encodeURIComponent(name),
              'POST', null, function (data) {
    if (!data.ok) { toast('Delete was not confirmed', true); return; }
    toast('Deleted ' + name);
    fetchFiles();
  });
}
