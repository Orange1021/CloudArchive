import { API_CONFIG, normalizeFileUrl } from '../config';

export const fetchSharedFiles = async (start = 0, count = 50) => {
  const response = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.SHARE}?cmd=list_public`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ start, count })
  });

  const data = await response.json();
  if (data.code === 0) {
    return {
      files: (data.files || []).map(file => ({
        ...file,
        name: file.file_name,
        url: normalizeFileUrl(file.url),
      })),
      total: data.count || 0
    };
  }
  throw new Error(data.msg || '??????????');
};

export const resolveShare = async (shareId, code = '') => {
  const response = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.SHARE}?cmd=resolve`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      share_id: shareId,
      code
    })
  });

  const data = await response.json();
  if (data.code !== 0) {
    throw new Error(data.msg || '??????');
  }
  return data;
};

export const buildShareLink = (shareId, shareCode = '') => {
  const base = `${window.location.origin}/s/${encodeURIComponent(shareId)}`;
  if (shareCode) {
    return `${base}?code=${encodeURIComponent(shareCode)}`;
  }
  return base;
};

export const fetchSharedFilesRanking = async (start = 0, count = 50) => {
  const response = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.SHARE}?cmd=ranking`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ start, count })
  });

  const data = await response.json();
  if (data.code === 0) {
    return {
      files: (data.files || []).map(file => ({
        ...file,
        url: normalizeFileUrl(file.url),
      })),
      total: data.count || 0
    };
  }
  throw new Error(data.msg || '????????');
};

export const saveSharedFile = async (file, user) => {
  const response = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.SHARE}?cmd=save`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      token: user.token,
      user: user.username,
      owner: file.user,
      md5: file.md5,
      filename: file.file_name || file.name
    })
  });

  const data = await response.json();
  if (data.code === 5) {
    throw new Error('?????');
  }
  if (data.code !== 0) {
    throw new Error(data.msg || '????');
  }
  return data;
};
