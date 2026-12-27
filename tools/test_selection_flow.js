// Exercise the direct silent Wobkot/Relapse runner in frontend/autoloader/app.js
// and verify the server holds no exploit-selection state.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

const appSrc = fs.readFileSync('frontend/autoloader/app.js', 'utf8');

function loadRunner(options = {}) {
  let initCalls = 0;
  let relapseCalls = 0;
  let closeCalls = 0;
  let timeoutScheduled = 0;
  let redirectedTo = null;
  const fetchCalls = [];
  const pendingTimers = [];

  const sandbox = {
    document: { title: '' },
    location: {
      replace: (url) => { redirectedTo = url; },
    },
    fetch: options.fetch !== undefined ? options.fetch : (url, init) => {
      fetchCalls.push({ url, init });
      if (options.probeAlive) return Promise.resolve({ type: 'opaque' });
      if (options.probeHang) return new Promise(() => {});
      return Promise.reject(new TypeError('ECONNREFUSED'));
    },
    setTimeout: (fn, ms) => {
      timeoutScheduled++;
      const id = pendingTimers.length + 1;
      pendingTimers.push({ id, fn, ms, cleared: false });
      if (options.fireProbeTimeout && ms >= 500) {
        Promise.resolve().then(() => {
          if (!pendingTimers[id - 1].cleared) fn();
        });
      }
      return id;
    },
    clearTimeout: (id) => {
      if (pendingTimers[id - 1]) pendingTimers[id - 1].cleared = true;
    },
    close: () => { closeCalls++; },
    WKAL_DISABLE_AUTORUN: !options.autorun,
    WKAL_PAGE: options.page || { appName: 'kstuff-ng', payloadName: 'kstuff-ng', version: '0.9.1-test' },
    wobkot: options.noWobkot ? undefined : {
      initialize: async () => {
        initCalls++;
        if (options.initFails) throw new Error('init failed');
        return {
          chain: {
            syscall: async (nr) => {
              assert.equal(nr, 24, 'expected SYS_getuid (24)');
              return {
                low: options.uidLow !== undefined ? options.uidLow : (options.jailbroken ? 0 : 1000),
                hi: options.uidHi !== undefined ? options.uidHi : 0,
              };
            },
          },
        };
      },
      runRelapse: async () => {
        relapseCalls++;
        if (options.relapseFails) throw new Error('relapse failed');
      },
    },
  };
  sandbox.window = sandbox;
  sandbox.top = sandbox;
  vm.createContext(sandbox);
  vm.runInContext(appSrc, sandbox);
  return {
    sandbox,
    run: () => sandbox.WKAL_RUN_AUTOLOADER(),
    counts: () => ({ initCalls, relapseCalls, closeCalls, timeoutScheduled, redirectedTo, fetchCalls }),
  };
}

(async () => {
  // Flow A: Already jailbroken (uid 0) -> skips Relapse and closes browser.
  {
    const env = loadRunner({ jailbroken: true });
    const res = await env.run();
    assert.equal(res.skipped, true);
    assert.equal(env.counts().initCalls, 1);
    assert.equal(env.counts().relapseCalls, 0, 'Must not run Relapse if already jailbroken');
    assert.equal(env.counts().closeCalls, 1, 'Must request closing the browser when already jailbroken');
    assert.equal(env.counts().timeoutScheduled, 1);
    assert.equal(typeof env.sandbox.writeLog, 'function', 'Must install silent writeLog');
    assert.equal(typeof env.sandbox.alert, 'function', 'Must install silent alert');
  }

  // Flow B: Normal boot (uid 1000) -> runs Wobkot Relapse once and closes browser.
  {
    const env = loadRunner({
      page: { appName: 'PSWloader', payloadName: 'PSWloader', version: '0.9.1-test', buildTime: 'now' },
    });
    const res = await env.run();
    assert.equal(res.skipped, false);
    assert.equal(env.counts().initCalls, 1);
    assert.equal(env.counts().relapseCalls, 1, 'Must execute Wobkot Relapse once');
    assert.equal(env.counts().closeCalls, 1, 'Must request closing the browser after Relapse');
    assert.equal(env.sandbox.document.title, 'PSWloader v0.9.1-test (built now)');
  }

  // Flow C: A failed kernel exploit must reject without closing the browser.
  {
    const env = loadRunner({ relapseFails: true });
    await assert.rejects(env.run(), /relapse failed/);
    assert.equal(env.counts().initCalls, 1);
    assert.equal(env.counts().relapseCalls, 1);
    assert.equal(env.counts().closeCalls, 0, 'Must not close browser if exploit failed');
  }

  // Flow D: Missing Wobkot runtime must reject without closing the browser.
  {
    const env = loadRunner({ noWobkot: true });
    await assert.rejects(env.run(), /unavailable/);
    assert.equal(env.counts().closeCalls, 0);
  }

  // Flow E: Web UI profile with daemon already listening -> direct redirect, no Wobkot/Relapse.
  {
    const env = loadRunner({
      probeAlive: true,
      noWobkot: true,
      page: {
        appName: 'File Manager',
        payloadName: 'Web File Manager',
        version: '2',
        webUiUrl: 'http://127.0.0.1:8888/',
        webUiProbeUrl: 'http://127.0.0.1:8888/icon0.png',
      },
    });
    const res = await env.run();
    assert.equal(res.skipped, true);
    assert.equal(res.redirected, true);
    assert.equal(env.counts().redirectedTo, 'http://127.0.0.1:8888/');
    assert.equal(env.counts().initCalls, 0, 'Must not initialize Wobkot when Web UI is already running');
    assert.equal(env.counts().relapseCalls, 0, 'Must not run Relapse when Web UI is already running');
    assert.equal(env.counts().closeCalls, 0, 'Must not close browser when redirecting to Web UI');
    assert.equal(env.counts().fetchCalls.length, 1);
    assert.equal(env.counts().fetchCalls[0].url, 'http://127.0.0.1:8888/icon0.png');
    assert.equal(env.counts().fetchCalls[0].init.mode, 'no-cors');
  }

  // Flow F: Web UI profile on cold boot (ECONNREFUSED) -> runs Wobkot/Relapse normally.
  {
    const env = loadRunner({
      probeAlive: false,
      page: {
        appName: 'File Manager',
        payloadName: 'Web File Manager',
        version: '2',
        webUiUrl: 'http://127.0.0.1:8888/',
        webUiProbeUrl: 'http://127.0.0.1:8888/icon0.png',
      },
    });
    const res = await env.run();
    assert.equal(res.skipped, false);
    assert.equal(env.counts().redirectedTo, null);
    assert.equal(env.counts().initCalls, 1);
    assert.equal(env.counts().relapseCalls, 1);
    assert.equal(env.counts().closeCalls, 1);
  }

  // Flow G: Web UI probe timeout falls through to Wobkot without hanging (and aborts fetch when supported).
  {
    let aborted = 0;
    const env = loadRunner({
      probeHang: true,
      fireProbeTimeout: true,
      page: {
        appName: 'Web Server',
        payloadName: 'websrv',
        version: '2',
        webUiUrl: 'http://127.0.0.1:8080/',
        webUiProbeUrl: 'http://127.0.0.1:8080/',
      },
    });
    env.sandbox.AbortController = function () {
      this.signal = { aborted: false };
      this.abort = () => { this.signal.aborted = true; aborted++; };
    };
    const res = await env.run();
    assert.equal(res.skipped, false);
    assert.equal(env.counts().redirectedTo, null);
    assert.equal(env.counts().relapseCalls, 1);
    assert.equal(aborted, 1, 'Timed-out Web UI probe must abort its pending fetch');
  }

  // Flow H: Autorun failure closes the blank browser instead of leaving it stuck.
  {
    const env = loadRunner({ autorun: true, relapseFails: true });
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(env.counts().relapseCalls, 1);
    assert.equal(env.counts().closeCalls, 1, 'Autorun catch must close browser on unhandled failure');
  }

  // Flow I: Concurrent calls are single-flight and non-zero uid.hi is NOT treated as uid 0.
  {
    const env = loadRunner({ uidLow: 0, uidHi: 1 });
    const [r1, r2] = await Promise.all([env.run(), env.run()]);
    assert.equal(r1.skipped, false, 'non-zero uid.hi must not be mistaken for root uid 0');
    assert.equal(r2.skipped, false);
    assert.equal(env.counts().initCalls, 1, 'Concurrent runAutoloader calls must be single-flight');
    assert.equal(env.counts().relapseCalls, 1, 'Relapse must execute only once');
  }

  // Modular AppCache build architecture:
  const makefile = fs.readFileSync('Makefile', 'utf8');
  assert(makefile.includes('build/autoloader'),
    'Makefile must stage the modular autoloader');
  assert(!makefile.includes('build/autoloader/$$chain.html'),
    'Makefile should not build separate chain pages');

  // The server holds no selection state and gates manifest per request:
  const httpServer = fs.readFileSync('src/http_server.c', 'utf8');
  for (const gone of ['selected_exploit', 'active_exploit', '# selected exploit']) {
    assert(!httpServer.includes(gone), 'src/http_server.c still references ' + gone);
  }
  assert(!/^static atomic_int .*exploit/m.test(httpServer),
    'the server must not keep a remembered choice');
  for (const present of [
    'static int firmware_supported(struct MHD_Connection *conn) {',
    'return fw >= 3.00f && fw <= 13.60f;',
    'int cache_allowed = firmware_supported(conn);',
    'if (entry_page && !cache_allowed) {',
  ]) {
    assert(httpServer.includes(present),
      'src/http_server.c should still gate the manifest per request: ' + present);
  }

  console.log('Direct runner checks passed: silent Wobkot/Relapse dispatch, auto-close, and per-request manifest gate.');
})().catch(error => { console.error(error); process.exitCode = 1; });
