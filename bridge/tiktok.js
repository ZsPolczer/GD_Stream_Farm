import { TikTokLiveConnection, WebcastEvent } from 'tiktok-live-connector';

const RETRY_MS = 15000;

/**
 * Starts a TikTok LIVE connection and forwards chat, gifts and follows.
 * The library needs a signing key for most rooms. A free Euler Stream key works.
 */
export function startTikTok({ username, signApiKey, onChat, onGift, onFollow, onStatus }) {
  let stopped = false;
  let connection = null;
  let retryTimer = null;

  const owner = String(username).replace(/^@/, '').toLowerCase();

  const scheduleRetry = (reason) => {
    if (stopped) return;
    onStatus({ connected: false, error: reason });
    clearTimeout(retryTimer);
    retryTimer = setTimeout(connect, RETRY_MS);
  };

  const userOf = (data) => data?.uniqueId ?? data?.nickname ?? 'viewer';

  const connect = async () => {
    if (stopped) return;
    try {
      connection = new TikTokLiveConnection(username, {
        signApiKey: signApiKey || undefined,
        processInitialData: false,
        enableExtendedGiftInfo: true,
      });

      connection.on(WebcastEvent.CHAT, (data) => {
        const user = userOf(data);
        const comment = String(data?.comment ?? '').trim();
        if (!comment) return;
        onChat({
          user,
          comment,
          isModerator: Boolean(data?.isModerator),
          isOwner: String(user).toLowerCase() === owner,
        });
      });

      connection.on(WebcastEvent.GIFT, (data) => {
        // Gift streaks fire many partial events. Act only on the last one.
        if (data?.giftType === 1 && !data?.repeatEnd) return;
        onGift({
          user: userOf(data),
          giftId: String(data?.giftId ?? ''),
          giftName: data?.giftName ?? data?.extendedGiftInfo?.name ?? 'gift',
          count: Number(data?.repeatCount ?? 1),
          diamondCount: Number(data?.diamondCount ?? 0),
        });
      });

      connection.on(WebcastEvent.FOLLOW, (data) => {
        onFollow({ user: userOf(data) });
      });

      connection.on('disconnected', () => scheduleRetry('disconnected'));
      connection.on('streamEnd', () => scheduleRetry('stream ended'));
      connection.on('error', (err) => {
        onStatus({ connected: false, error: String(err?.message ?? err) });
      });

      await connection.connect();
      if (stopped) return;
      onStatus({ connected: true, error: null });
    } catch (err) {
      scheduleRetry(String(err?.message ?? err));
    }
  };

  connect();

  return {
    stop() {
      stopped = true;
      clearTimeout(retryTimer);
      if (connection) {
        connection.disconnect().catch(() => {});
      }
    },
  };
}
