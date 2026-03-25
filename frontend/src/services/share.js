import { API_CONFIG } from '../config';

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
        url: file.url ? file.url.replace(API_CONFIG.STORAGE_URL, API_CONFIG.BASE_URL) : '',
      })),
      total: data.count || 0
    };
  }
  throw new Error(data.msg || '鑾峰彇鍏变韩鏂囦欢鍒楄〃澶辫触');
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
    throw new Error(data.msg || '分享链接无效');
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
        url: file.url ? file.url.replace(API_CONFIG.STORAGE_URL, API_CONFIG.BASE_URL) : '',
      })),
      total: data.count || 0
    };
  }
  throw new Error(data.msg || '鑾峰彇涓嬭浇鎺掕澶辫触');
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
    throw new Error('文件已存在');
  }
  if (data.code !== 0) {
    throw new Error(data.msg || '杞瓨澶辫触');
  }
  return data;
};




