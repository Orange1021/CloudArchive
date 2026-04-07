export const API_CONFIG = {
  BASE_URL: '',
  ENDPOINTS: {
    AUTH: '/api/auth',
    FILE: '/api/file',
    SHARE: '/api/share',
    AI: '/api/ai'
  },
  CHUNK_SIZE: 10 * 1024 * 1024,
  CHUNK_THRESHOLD: 10 * 1024 * 1024,
  CHUNK_UPLOAD_CONCURRENCY: 3
};

export const normalizeFileUrl = (rawUrl) => {
  if (!rawUrl) return '';

  const base = API_CONFIG.BASE_URL || '';

  if (/^https?:\/\//i.test(rawUrl)) {
    const m = rawUrl.match(/^https?:\/\/[^/]+(\/.*)?$/i);
    const path = m && m[1] ? m[1] : '';
    return path ? `${base}${path}` : `${base}/`;
  }

  if (rawUrl.startsWith('/')) {
    return `${base}${rawUrl}`;
  }

  return `${base}/${rawUrl}`;
};
