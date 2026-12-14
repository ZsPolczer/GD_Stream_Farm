import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { startTikTok } from './tiktok.js';

const here = path.dirname(fileURLToPath(import.meta.url));

try {
  process.loadEnvFile(path.join(here, '.env'));
} catch {
  // .env is optional
}

const config = loadConfig();

function loadConfig() {
  let fileConfig = {};
  const configPath = path.join(here, 'config.json');
  if (fs.existsSync(configPath)) {
    try {
      fileConfig = JSON.parse(fs.readFileSync(configPath, 'utf8'));
    } catch (err) {
      console.error('config.json is not valid JSON:', err.message);
      process.exit(1);
    }
  }

  const defaults = {
    port: 38473,
    tiktokUsername: '',
    ownerUsername: '',
    levelRequests: true,
    giftActions: {
      rose: { action: 'slow', seconds: 10 },
      tiktok: { action: 'speed', seconds: 10 },
      galaxy: { action: 'reset', seconds: 0 },
    },
    defaultGiftAction: null,
    followAction: { action: 'slow', seconds: 5 },
  };

  return {
    ...defaults,
    ...fileConfig,
    port: Number(process.env.BRIDGE_PORT || fileConfig.port || defaults.port),
    tiktokUsername: process.env.TIKTOK_USERNAME || fileConfig.tiktokUsername || '',
    signApiKey: process.env.TIKTOK_SIGN_API_KEY || fileConfig.signApiKey || '',
  };
}

const MAX_EVENTS = 500;
const queue = [];
let nextId = 1;
let latest = 0;
let levelRequestsEnabled = config.levelRequests !== false;

function normalizeAction(value) {
  if (!value) return null;
  if (typeof value === 'string') return { action: value, seconds: 0 };
  if (typeof value === 'object' && value.action) {
    return { action: String(value.action), seconds: Number(value.seconds ?? 0) };
  }
  return null;
}

const giftMap = new Map(
  Object.entries(config.giftActions ?? {}).map(([name, value]) => [
    name.trim().toLowerCase(),
    normalizeAction(value),
  ]),
);

function resolveGiftAction(giftName, giftId = '') {
  const nameKey = String(giftName).trim().toLowerCase();
  const idKey = String(giftId).trim().toLowerCase();
  return (
    giftMap.get(nameKey) ??
    (idKey ? giftMap.get(idKey) : undefined) ??
    normalizeAction(config.defaultGiftAction) ??
    { action: 'none', seconds: 0 }
  );
}

function addEvent(event) {
  const full = { ...event, id: nextId++, ts: Date.now() };
  latest = full.id;
  queue.push(full);
  if (queue.length > MAX_EVENTS) queue.shift();

  const details = [full.user, full.gift, full.name, full.action, full.message].filter(Boolean).join(' ');
  console.log(`[${full.id}] ${full.type}${details ? ' - ' + details : ''}`);
  return full;
}

function handleChat({ user = 'viewer', comment = '', isModerator = false, isOwner = false } = {}) {
  const text = String(comment).trim();
  if (!text.startsWith('!')) return;

  const body = text.slice(1).trim();
  if (!body) return;

  const lower = body.toLowerCase();
  if (lower === 'requests on' || lower === 'requests off') {
    if (!isModerator && !isOwner) return;
    levelRequestsEnabled = lower === 'requests on';
    addEvent({
      type: 'notice',
      message: levelRequestsEnabled ? 'Level requests are ON' : 'Level requests are OFF',
    });
    return;
  }

  if (!levelRequestsEnabled) return;
  if (body.length > 40) return;

  addEvent({ type: 'level_request', name: body, user });
}

function handleGift({ user = 'viewer', giftName = 'gift', giftId = '', count = 1 } = {}) {
  const action = resolveGiftAction(giftName, giftId);
  addEvent({
    type: 'gift',
    user,
    gift: giftName,
    giftId,
    count: Number(count),
    action: action.action,
    seconds: action.seconds,
  });
}

function handleFollow({ user = 'viewer' } = {}) {
  const action = normalizeAction(config.followAction) ?? { action: 'none', seconds: 0 };
  addEvent({ type: 'follow', user, action: action.action, seconds: action.seconds });
}

function handleSimulate(body) {
  if (!body || typeof body !== 'object') return { error: 'body must be a JSON object' };

  switch (String(body.type ?? '')) {
    case 'chat':
      handleChat({
        user: body.user ?? 'tester',
        comment: body.comment ?? '',
        isModerator: Boolean(body.isModerator),
        isOwner: Boolean(body.isOwner),
      });
      return { ok: true };
    case 'gift':
      handleGift({
        user: body.user ?? 'tester',
        giftName: body.gift ?? body.giftName ?? 'Rose',
        giftId: body.giftId ?? '',
        count: body.count ?? 1,
      });
      return { ok: true };
    case 'follow':
      handleFollow({ user: body.user ?? 'tester' });
      return { ok: true };
    case 'level_request':
      if (!levelRequestsEnabled) return { error: 'level requests are off' };
      addEvent({
        type: 'level_request',
        name: String(body.name ?? '').slice(0, 40),
        user: body.user ?? 'tester',
      });
      return { ok: true };
    default:
      return { error: 'type must be chat, gift, follow or level_request' };
  }
}

let tiktokStatus = { configured: false, connected: false, error: null };
let tiktok = null;

const username = String(config.tiktokUsername || '').replace(/^@/, '');
if (username) {
  tiktokStatus = { configured: true, connected: false, error: null };
  tiktok = startTikTok({
    username,
    signApiKey: config.signApiKey,
    onChat: handleChat,
    onGift: handleGift,
    onFollow: handleFollow,
    onStatus: (status) => {
      tiktokStatus = { configured: true, ...status };
      if (status.error) console.log(`[tiktok] ${status.error}`);
      else console.log('[tiktok] connected');
    },
  });
} else {
  console.log('[tiktok] no username set; server runs without TikTok');
}

function sendJson(res, code, value) {
  const text = JSON.stringify(value);
  res.writeHead(code, {
    'content-type': 'application/json; charset=utf-8',
    'content-length': Buffer.byteLength(text),
  });
  res.end(text);
}

function readJson(req, res, callback) {
  let body = '';
  req.on('data', (chunk) => {
    body += chunk;
    if (body.length > 16384) {
      sendJson(res, 413, { error: 'body too large' });
      req.destroy();
    }
  });
  req.on('end', () => {
    try {
      callback(body ? JSON.parse(body) : {});
    } catch {
      sendJson(res, 400, { error: 'invalid JSON' });
    }
  });
}

const allowedSimulate = process.env.ALLOW_SIMULATE === '1' || process.argv.includes('--simulate');

const server = http.createServer((req, res) => {
  const url = new URL(req.url, 'http://127.0.0.1');

  if (req.method === 'GET' && url.pathname === '/health') {
    sendJson(res, 200, {
      ok: true,
      latest,
      queue: queue.length,
      levelRequestsEnabled,
      tiktok: tiktokStatus,
      simulate: allowedSimulate,
    });
    return;
  }

  if (req.method === 'GET' && url.pathname === '/events') {
    const sinceParam = url.searchParams.get('since');
    if (sinceParam === null) {
      // No cursor yet: tell the mod where the queue ends, send no old events.
      sendJson(res, 200, { latest, events: [] });
      return;
    }
    const since = Number(sinceParam);
    if (!Number.isFinite(since)) {
      sendJson(res, 400, { error: 'since must be a number' });
      return;
    }
    sendJson(res, 200, { latest, events: queue.filter((event) => event.id > since) });
    return;
  }

  if (req.method === 'POST' && url.pathname === '/simulate') {
    if (!allowedSimulate) {
      sendJson(res, 403, { error: 'simulate is disabled; start with ALLOW_SIMULATE=1' });
      return;
    }
    readJson(req, res, (body) => {
      const result = handleSimulate(body);
      sendJson(res, result.error ? 400 : 200, result);
    });
    return;
  }

  sendJson(res, 404, { error: 'not found' });
});

server.listen(config.port, '127.0.0.1', () => {
  console.log(`[bridge] listening on http://127.0.0.1:${config.port}`);
  if (allowedSimulate) console.log('[bridge] simulate endpoint is ON');
});

function shutdown() {
  if (tiktok) tiktok.stop();
  server.close(() => process.exit(0));
  setTimeout(() => process.exit(0), 1000).unref();
}

process.on('SIGINT', shutdown);
process.on('SIGTERM', shutdown);
