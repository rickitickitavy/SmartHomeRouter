"""Development Scenario Explorer: floating panel + standalone page.

These controls are part of the mock server, never the product. They are
injected by the server at response time; nothing in data/ references them.
"""

PANEL_JS = r"""
(function () {
  "use strict";
  var params = new URLSearchParams(location.search);
  var forced = params.get("__panel") === "1";
  var script = document.currentScript;
  var hiddenByDefault = script && script.getAttribute("data-hidden") === "1";
  var state = null;
  var root = null;

  function el(tag, cls, text) {
    var node = document.createElement(tag);
    if (cls) node.className = cls;
    if (text != null) node.textContent = text;
    return node;
  }

  function api(path, options) {
    return fetch(path, Object.assign({ cache: "no-store" }, options || {}))
      .then(function (r) { return r.json(); });
  }

  function close() {
    if (root) { root.remove(); root = null; }
  }

  function build() {
    if (root) return root;
    root = el("div", "mock-panel");
    root.setAttribute("role", "dialog");
    root.setAttribute("aria-label", "Mock scenario controls");

    var head = el("div", "mock-head");
    var title = el("div", "mock-title", "MOCK ENVIRONMENT");
    var closeBtn = el("button", "mock-x", "×");
    closeBtn.setAttribute("aria-label", "Close mock controls");
    closeBtn.onclick = close;
    head.append(title, closeBtn);

    var body = el("div", "mock-body");
    var info = el("div", "mock-info");
    info.textContent = "Loading…";
    body.appendChild(info);

    var scenWrap = el("div", "mock-scenarios");
    body.appendChild(el("div", "mock-label", "Scenario"));
    body.appendChild(scenWrap);

    var controls = el("div", "mock-controls");
    var userLabel = el("label", "mock-field", "User");
    var user = el("select", "mock-select");
    userLabel.appendChild(user);
    var seedLabel = el("label", "mock-field", "Seed");
    var seed = el("input", "mock-input");
    seed.type = "number";
    seed.min = "1";
    seedLabel.appendChild(seed);
    var latencyLabel = el("label", "mock-field", "Latency ms");
    var latency = el("input", "mock-input");
    latency.type = "number";
    latency.min = "0";
    latency.step = "100";
    latencyLabel.appendChild(latency);
    controls.append(userLabel, seedLabel, latencyLabel);
    body.appendChild(controls);

    var actions = el("div", "mock-actions");
    var apply = el("button", "mock-btn mock-primary", "Apply & reload");
    apply.onclick = function () {
      var payload = {
        scenario: root.getAttribute("data-scenario") || "default",
        seed: Number(seed.value) || 42,
        user: user.value || undefined
      };
      api("/__mock/scenario", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(payload)
      }).then(function () {
        var url = new URL(location.href);
        url.searchParams.set("__scenario", payload.scenario);
        url.searchParams.set("__seed", String(payload.seed));
        if (payload.user) url.searchParams.set("__mock_user", payload.user);
        url.searchParams.delete("__panel");
        location.href = url.toString();
      });
    };
    var reset = el("button", "mock-btn", "Reset data");
    reset.onclick = function () {
      api("/__mock/reset", { method: "POST", headers: { "Content-Type": "application/json" }, body: "{}" })
        .then(function () { location.reload(); });
    };
    var copy = el("button", "mock-btn", "Copy URL");
    copy.onclick = function () {
      navigator.clipboard.writeText(location.href).then(function () {
        copy.textContent = "Copied";
        setTimeout(function () { copy.textContent = "Copy URL"; }, 1200);
      });
    };
    actions.append(apply, reset, copy);
    body.appendChild(actions);

    var faultWrap = el("div", "mock-faults");
    body.appendChild(el("div", "mock-label", "Fault injection"));
    [["None", 0], ["500 server", 500], ["403 forbidden", 403], ["429 rate limit", 429], ["2.5 s latency", 2500]]
      .forEach(function (pair) {
        var b = el("button", "mock-chip", pair[0]);
        b.onclick = function () {
          if (pair[1] === 2500) {
            api("/__mock/faults", { method: "POST", headers: { "Content-Type": "application/json" },
              body: JSON.stringify({ latencyMs: 2500 }) }).then(function () { location.reload(); });
            return;
          }
          api("/__mock/faults", { method: "POST", headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ faults: pair[1] ? [{ path: "/api/", status: pair[1] }] : [] }) })
            .then(function () { location.reload(); });
        };
        faultWrap.appendChild(b);
      });
    body.appendChild(faultWrap);

    var links = el("div", "mock-links");
    links.innerHTML =
      '<a href="/__design/scenarios.html" target="_blank" rel="noopener">Scenario explorer</a>' +
      '<a href="/__mock/coverage" target="_blank" rel="noopener">Coverage</a>' +
      '<a href="/__mock/diagnostics" target="_blank" rel="noopener">Diagnostics</a>' +
      '<a href="/__mock/routes" target="_blank" rel="noopener">Routes</a>';
    body.appendChild(links);

    var foot = el("div", "mock-foot", "Development only · never shipped in firmware");
    root.append(head, body, foot);

    var style = el("style");
    style.textContent = `
      .mock-panel{position:fixed;right:16px;bottom:16px;z-index:2147483000;width:340px;max-height:78vh;
        overflow:auto;background:#0d1117;color:#e6edf3;border:1px solid #30363d;border-radius:10px;
        box-shadow:0 18px 48px rgba(0,0,0,.5);font:12px/1.45 ui-monospace,SFMono-Regular,Menlo,monospace}
      .mock-head{display:flex;align-items:center;justify-content:space-between;padding:10px 12px;
        border-bottom:1px solid #21262d;position:sticky;top:0;background:#0d1117}
      .mock-title{letter-spacing:.12em;font-size:10px;color:#7ee787}
      .mock-x{background:none;border:0;color:#8b949e;font-size:18px;cursor:pointer;line-height:1}
      .mock-body{padding:10px 12px;display:flex;flex-direction:column;gap:10px}
      .mock-info{color:#8b949e;white-space:pre-wrap}
      .mock-label{font-size:10px;letter-spacing:.1em;color:#8b949e;text-transform:uppercase}
      .mock-scenarios{display:flex;flex-wrap:wrap;gap:6px;max-height:170px;overflow:auto}
      .mock-scenario{background:#161b22;border:1px solid #30363d;color:#c9d1d9;border-radius:5px;
        padding:4px 7px;cursor:pointer;font:inherit}
      .mock-scenario:hover{border-color:#58a6ff}
      .mock-scenario.is-active{border-color:#7ee787;color:#7ee787}
      .mock-controls{display:grid;grid-template-columns:1fr 1fr;gap:8px}
      .mock-field{display:flex;flex-direction:column;gap:3px;color:#8b949e;font-size:10px}
      .mock-select,.mock-input{background:#161b22;color:#e6edf3;border:1px solid #30363d;border-radius:5px;
        padding:4px 6px;font:inherit;min-width:0}
      .mock-actions{display:flex;gap:6px;flex-wrap:wrap}
      .mock-btn{background:#21262d;color:#e6edf3;border:1px solid #30363d;border-radius:5px;
        padding:5px 8px;cursor:pointer;font:inherit}
      .mock-primary{background:#238636;border-color:#2ea043}
      .mock-faults{display:flex;flex-wrap:wrap;gap:6px}
      .mock-chip{background:transparent;color:#c9d1d9;border:1px solid #30363d;border-radius:999px;
        padding:3px 8px;cursor:pointer;font:inherit;font-size:11px}
      .mock-links{display:flex;flex-wrap:wrap;gap:10px;border-top:1px solid #21262d;padding-top:8px}
      .mock-links a{color:#58a6ff;text-decoration:none}
      .mock-foot{color:#484f58;font-size:10px;padding:8px 12px;border-top:1px solid #21262d}
    `;
    document.head.appendChild(style);
    document.body.appendChild(root);

    Promise.all([api("/__mock/state"), api("/__mock/scenarios"), api("/__mock/credentials")]).then(function (res) {
      state = res[0];
      var catalogue = res[1];
      var credentials = res[2];
      info.textContent =
        "scenario " + state.scenario + " · seed " + state.seed + " · user " + (state.user || "none") + "\n" +
        state.counts.devices + " devices · " + state.counts.consoles + " consoles · rev " + state.revision;
      seed.value = state.seed;
      latency.value = state.latencyMs;
      user.innerHTML = "";
      credentials.users.forEach(function (u) {
        var opt = el("option", null, u.userName + (u.isAdmin ? " (admin)" : "") + (u.isBlocked ? " (blocked)" : ""));
        opt.value = u.userName;
        if (u.userName === state.user) opt.selected = true;
        user.appendChild(opt);
      });
      root.setAttribute("data-scenario", state.scenario);
      catalogue.scenarios.forEach(function (s) {
        var b = el("button", "mock-scenario" + (s.id === state.scenario ? " is-active" : ""), s.title);
        b.title = s.id + " — " + s.description;
        b.onclick = function () {
          var url = new URL(location.href);
          url.searchParams.set("__scenario", s.id);
          url.searchParams.set("__panel", "1");
          location.href = url.toString();
        };
        scenWrap.appendChild(b);
      });
    }).catch(function (err) {
      info.textContent = "Mock controls unavailable: " + err;
    });

    return root;
  }

  document.addEventListener("keydown", function (event) {
    if (event.ctrlKey && event.shiftKey && (event.key === "M" || event.key === "m")) {
      event.preventDefault();
      if (root) { close(); } else { build(); }
    }
  });

  window.__MOCK = window.__MOCK || {};
  window.__MOCK.panel = function () { return build(); };
  window.__MOCK.close = close;

  if (forced) build();

  document.addEventListener("DOMContentLoaded", function () {
    var launcher = el("button", "mock-launcher", "MOCK");
    launcher.title = "Open mock scenario controls (Ctrl+Shift+M)";
    launcher.style.cssText =
      "position:fixed;left:8px;bottom:8px;z-index:2147482999;opacity:0;width:44px;height:20px;" +
      "border:0;background:transparent;color:#7ee787;font:10px ui-monospace,monospace;cursor:pointer";
    launcher.onclick = build;
    if (!hiddenByDefault || forced) document.body.appendChild(launcher);
  });
})();
"""

SCENARIO_PAGE = r"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Mini-HA mock scenarios — development</title>
<style>
  :root { color-scheme: dark; --bg:#0b1015; --panel:#131b23; --line:#243140; --text:#e6edf3; --muted:#93a4b5; --accent:#7ee787; --link:#69b1ff; }
  * { box-sizing: border-box; }
  body { margin:0; background:var(--bg); color:var(--text); font:14px/1.5 ui-sans-serif,system-ui,sans-serif; }
  header { padding:28px 32px 20px; border-bottom:1px solid var(--line); }
  h1 { margin:0 0 6px; font-size:22px; letter-spacing:-.01em; }
  .sub { color:var(--muted); max-width:80ch; }
  main { padding:24px 32px 64px; display:grid; gap:28px; }
  h2 { font-size:13px; text-transform:uppercase; letter-spacing:.14em; color:var(--muted); margin:0 0 10px; }
  .grid { display:grid; grid-template-columns:repeat(auto-fill,minmax(280px,1fr)); gap:10px; }
  .card { background:var(--panel); border:1px solid var(--line); border-radius:8px; padding:12px 14px; display:flex; flex-direction:column; gap:6px; }
  .card a { color:var(--text); text-decoration:none; font-weight:600; }
  .card a:hover { color:var(--accent); }
  .card p { margin:0; color:var(--muted); font-size:12.5px; }
  .meta { font:11px ui-monospace,monospace; color:#6d7f90; display:flex; gap:10px; flex-wrap:wrap; }
  .bar { display:flex; gap:10px; flex-wrap:wrap; align-items:center; margin-bottom:8px; }
  .bar a, .bar button { color:var(--link); background:none; border:1px solid var(--line); border-radius:6px; padding:4px 9px; font:12px ui-monospace,monospace; text-decoration:none; cursor:pointer; }
  table { width:100%; border-collapse:collapse; font-size:12.5px; }
  th,td { text-align:left; padding:6px 8px; border-bottom:1px solid var(--line); vertical-align:top; }
  th { color:var(--muted); font-weight:500; font-size:11px; text-transform:uppercase; letter-spacing:.08em; }
  code { font:12px ui-monospace,monospace; color:#a5d6ff; }
  .ok { color:var(--accent); } .bad { color:#ff7b72; }
</style>
</head>
<body>
<header>
  <h1>Mock scenarios &amp; coverage</h1>
  <p class="sub">Development-only scenario explorer for the Mini-HA router console. Every link opens the real
  application shell against deterministic synthetic data. No backend, no credentials, no production data.</p>
</header>
<main>
  <section>
    <h2>Scenarios</h2>
    <div class="bar">
      <button onclick="fetch('/__mock/reset',{method:'POST'}).then(()=>location.reload())">Reset synthetic data</button>
      <a href="/" target="_blank" rel="noopener">Open console</a>
      <a href="/user" target="_blank" rel="noopener">Open simple-user page</a>
      <a href="/__mock/coverage" target="_blank" rel="noopener">Raw coverage JSON</a>
      <a href="/__mock/routes" target="_blank" rel="noopener">Route inventory</a>
    </div>
    <div id="scenarios" class="grid"></div>
  </section>
  <section>
    <h2>Sign-in accounts</h2>
    <div id="credentials"></div>
  </section>
  <section>
    <h2>Coverage</h2>
    <div id="coverage"></div>
  </section>
  <section>
    <h2>Recent requests</h2>
    <div id="diagnostics"></div>
  </section>
</main>
<script>
function esc(v){var d=document.createElement('div');d.textContent=String(v==null?'':v);return d.innerHTML;}
function get(p){return fetch(p,{cache:'no-store'}).then(r=>r.json());}
get('/__mock/scenarios').then(function(data){
  var host=document.getElementById('scenarios');
  data.scenarios.forEach(function(s){
    var card=document.createElement('div'); card.className='card';
    card.innerHTML='<a href="/?__scenario='+encodeURIComponent(s.id)+'" target="_blank" rel="noopener">'+esc(s.title)+'</a>'+
      '<p>'+esc(s.description)+'</p>'+
      '<div class="meta"><span>'+esc(s.id)+'</span><span>'+esc(s.category)+'</span><span>'+esc(s.profile)+'</span><span>'+esc(s.user)+'</span></div>';
    host.appendChild(card);
  });
});
get('/__mock/credentials').then(function(data){
  var t=document.createElement('table');
  t.innerHTML='<tr><th>User</th><th>Password</th><th>Role</th><th>State</th></tr>';
  data.users.forEach(function(u){
    t.innerHTML+='<tr><td><code>'+esc(u.userName)+'</code></td><td><code>'+esc(u.password)+'</code></td><td>'+esc(u.isAdmin?'administrator':'member')+'</td><td class="'+(u.isBlocked?'bad':'ok')+'">'+esc(u.isBlocked?'blocked':'active')+'</td></tr>';
  });
  document.getElementById('credentials').appendChild(t);
});
get('/__mock/coverage').then(function(c){
  var t=document.createElement('table');
  t.innerHTML='<tr><th>Metric</th><th>Value</th></tr>'+
    '<tr><td>Expected operations</td><td>'+c.expectedCount+'</td></tr>'+
    '<tr><td>Implemented</td><td class="ok">'+c.implementedCount+'</td></tr>'+
    '<tr><td>Missing</td><td class="'+(c.missing.length?'bad':'ok')+'">'+c.missing.length+'</td></tr>'+
    '<tr><td>Unhandled at runtime</td><td class="'+(Object.keys(c.unhandled).length?'bad':'ok')+'">'+Object.keys(c.unhandled).length+'</td></tr>';
  document.getElementById('coverage').appendChild(t);
  if(c.missing.length){var p=document.createElement('p');p.textContent='Missing: '+c.missing.join(', ');document.getElementById('coverage').appendChild(p);}
});
get('/__mock/diagnostics').then(function(d){
  var t=document.createElement('table');
  t.innerHTML='<tr><th>Time</th><th>Method</th><th>Path</th><th>Status</th><th>ms</th></tr>';
  d.recent.slice(-40).reverse().forEach(function(r){
    t.innerHTML+='<tr><td>'+esc(r.at)+'</td><td>'+esc(r.method)+'</td><td><code>'+esc(r.path)+'</code></td><td class="'+(r.handled?'ok':'bad')+'">'+esc(r.status)+'</td><td>'+esc(r.ms)+'</td></tr>';
  });
  document.getElementById('diagnostics').appendChild(t);
});
</script>
</body>
</html>
"""
