import { API_CONFIG, normalizeFileUrl } from '../config';
import SparkMD5 from 'spark-md5';

const UPLOAD_IN_PROGRESS_MSG = 'upload in progress';
const UPLOAD_WAIT_POLL_MS = 2000;
const UPLOAD_WAIT_MAX_TRIES = 300;

export const fetchUserImages = async (user, order = 'normal') => {
  const response = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.FILE}?cmd=list&order=${encodeURIComponent(order)}`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      token: user.token,
      user: user.username,
      count: 200,
      start: 0
    })
  });

  const data = await response.json();
  if (data.code === 0) {
    return (data.files || []).map(file => ({
      ...file,
      name: file.file_name || file.filename,
      url: normalizeFileUrl(file.url),
      pv: file.pv || 0,
    }));
  }
  if (data.code === 4 || data.code === 1) {
    const err = new Error('token expired');
    err.tokenExpired = true;
    throw err;
  }
  throw new Error(data.msg || '????????');
};

const calculateMD5 = (file) => {
  return new Promise((resolve, reject) => {
    const chunkSize = 2 * 1024 * 1024;
    const chunks = Math.ceil(file.size / chunkSize);
    let currentChunk = 0;
    const spark = new SparkMD5.ArrayBuffer();
    const reader = new FileReader();

    reader.onload = (e) => {
      spark.append(e.target.result);
      currentChunk++;
      if (currentChunk < chunks) {
        loadNext();
      } else {
        resolve(spark.end());
      }
    };
    reader.onerror = reject;

    function loadNext() {
      const start = currentChunk * chunkSize;
      const end = Math.min(start + chunkSize, file.size);
      reader.readAsArrayBuffer(file.slice(start, end));
    }

    loadNext();
  });
};

const sleep = (ms) => new Promise(resolve => setTimeout(resolve, ms));

const isUploadInProgress = (resp) => {
  const msg = (resp && resp.msg ? String(resp.msg) : '').toLowerCase();
  return msg.includes(UPLOAD_IN_PROGRESS_MSG);
};

const waitForUploadReady = async (file, user, md5, onProgress) => {
  for (let i = 0; i < UPLOAD_WAIT_MAX_TRIES; i++) {
    const fastPass = await tryMd5FastPass(file, user, md5);
    if (fastPass.hit) {
      if (onProgress) onProgress(100);
      return { ...fastPass.data, fastPass: true, waited: true };
    }
    if (onProgress) onProgress(95);
    await sleep(UPLOAD_WAIT_POLL_MS);
  }

  throw new Error('upload in progress, please retry');
};

const getChunkUploadConcurrency = () => {
  const raw = Number(API_CONFIG.CHUNK_UPLOAD_CONCURRENCY || 3);
  if (!Number.isFinite(raw)) return 3;
  const normalized = Math.floor(raw);
  if (normalized < 1) return 1;
  if (normalized > 8) return 8;
  return normalized;
};

export const uploadImage = async (file, user, onProgress) => {
  const md5 = await calculateMD5(file);
  const fastPass = await tryMd5FastPass(file, user, md5);

  if (fastPass.hit) {
    if (onProgress) onProgress(100);
    return { ...fastPass.data, fastPass: true };
  }

  const threshold = Number(API_CONFIG.CHUNK_THRESHOLD || 0);
  if (threshold > 0 && file.size <= threshold) {
    return uploadDirect(file, user, md5, onProgress);
  }

  return uploadChunked(file, user, onProgress, md5);
};

const tryMd5FastPass = async (file, user, md5) => {
  const response = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.FILE}?cmd=md5_check`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      user: user.username,
      token: user.token,
      md5,
      fileName: file.name
    })
  });

  const data = await response.json();
  if (data.code === 4) {
    const err = new Error('token expired');
    err.tokenExpired = true;
    throw err;
  }
  if (data.code === 0 || data.code === 5) {
    return { hit: true, data };
  }
  return { hit: false, data };
};

const uploadDirect = async (file, user, md5, onProgress) => {
  if (onProgress) onProgress(10);

  const response = await fetch(
    `${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.FILE}?cmd=upload&md5=${encodeURIComponent(md5)}&filename=${encodeURIComponent(file.name)}&user=${encodeURIComponent(user.username)}&token=${encodeURIComponent(user.token)}`,
    {
      method: 'POST',
      headers: {
        'Content-Type': 'application/octet-stream',
        'Token': user.token,
        'X-User': user.username
      },
      body: file
    }
  );

  const data = await response.json();
  if (data.code === 4) {
    const err = new Error('token expired');
    err.tokenExpired = true;
    throw err;
  }
  if (isUploadInProgress(data)) {
    return waitForUploadReady(file, user, md5, onProgress);
  }
  if (data.code !== 0 && data.code !== 5) {
    throw new Error(data.msg || 'direct upload failed');
  }

  if (onProgress) onProgress(100);
  return data;
};

export const uploadChunked = async (file, user, onProgress, presetMd5 = '') => {
  const md5 = presetMd5 || await calculateMD5(file);
  const chunkSize = API_CONFIG.CHUNK_SIZE;
  const chunkCount = Math.ceil(file.size / chunkSize) || 1;

  if (onProgress) onProgress(0);

  const initRes = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.FILE}?cmd=chunk_init`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      user: user.username,
      token: user.token,
      filename: file.name,
      md5,
      size: file.size,
      chunkCount
    })
  });

  const initData = await initRes.json();
  if (initData.code === 4) {
    const err = new Error('token expired');
    err.tokenExpired = true;
    throw err;
  }
  if (isUploadInProgress(initData)) {
    return waitForUploadReady(file, user, md5, onProgress);
  }
  if (initData.code !== 0) {
    throw new Error(initData.msg || '???????');
  }

  const uploadedSet = new Set();
  const uploadedChunks = initData.uploadedChunks || initData.uploaded || '';
  if (uploadedChunks) {
    uploadedChunks.split(',').forEach(i => {
      const n = parseInt(i.trim(), 10);
      if (!Number.isNaN(n)) uploadedSet.add(n);
    });
  }

  let completed = uploadedSet.size;
  const pendingIndexes = [];
  for (let i = 0; i < chunkCount; i++) {
    if (!uploadedSet.has(i)) pendingIndexes.push(i);
  }

  if (onProgress) onProgress(Math.round((completed / chunkCount) * 90));

  if (pendingIndexes.length > 0) {
    const workerCount = Math.min(getChunkUploadConcurrency(), pendingIndexes.length);
    let cursor = 0;

    const runWorker = async () => {
      while (true) {
        const pos = cursor;
        cursor += 1;
        if (pos >= pendingIndexes.length) return;

        const index = pendingIndexes[pos];
        const start = index * chunkSize;
        const end = Math.min(start + chunkSize, file.size);
        const chunk = file.slice(start, end);

        const uploadRes = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.FILE}?cmd=chunk_upload&md5=${encodeURIComponent(md5)}&index=${index}&user=${encodeURIComponent(user.username)}&token=${encodeURIComponent(user.token)}`, {
          method: 'POST',
          headers: {
            'Content-Type': 'application/octet-stream',
            'Token': user.token,
            'X-User': user.username
          },
          body: chunk
        });

        const uploadData = await uploadRes.json();
        if (uploadData.code === 4) {
          const err = new Error('token expired');
          err.tokenExpired = true;
          throw err;
        }
        if (isUploadInProgress(uploadData)) {
          const err = new Error(UPLOAD_IN_PROGRESS_MSG);
          err.uploadInProgress = true;
          throw err;
        }
        if (uploadData.code !== 0) {
          throw new Error(uploadData.msg || `?? ${index} ????`);
        }

        completed++;
        if (onProgress) onProgress(Math.round((completed / chunkCount) * 90));
      }
    };

    try {
      const workers = Array.from({ length: workerCount }, () => runWorker());
      await Promise.all(workers);
    } catch (err) {
      if (err && err.uploadInProgress) {
        return waitForUploadReady(file, user, md5, onProgress);
      }
      throw err;
    }
  }

  const mergeRes = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.FILE}?cmd=chunk_merge`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      user: user.username,
      token: user.token,
      md5,
      filename: file.name
    })
  });

  const mergeData = await mergeRes.json();
  if (mergeData.code === 4) {
    const err = new Error('token expired');
    err.tokenExpired = true;
    throw err;
  }
  if (isUploadInProgress(mergeData)) {
    return waitForUploadReady(file, user, md5, onProgress);
  }
  if (mergeData.code !== 0) {
    throw new Error(mergeData.msg || '??????');
  }

  if (onProgress) onProgress(100);
  return mergeData;
};

export const downloadFile = async (image, user) => {
  const response = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.FILE}?cmd=download`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      token: user.token,
      user: user.username,
      owner: image.user,
      md5: image.md5,
      filename: image.file_name || image.name
    })
  });

  if (!response.ok) throw new Error('????');

  const contentType = response.headers.get('content-type');
  if (contentType && contentType.includes('application/json')) {
    const data = await response.json();
    throw new Error(data.msg || '????');
  }

  const disposition = response.headers.get('content-disposition');
  let filename = image.file_name || image.name || 'download';
  if (disposition) {
    const match = disposition.match(/filename[^;=\n]*=((['"]).*?\2|[^;\n]*)/);
    if (match && match[1]) filename = match[1].replace(/['"]/g, '');
  }

  const blob = await response.blob();
  const url = window.URL.createObjectURL(blob);
  const link = document.createElement('a');
  link.href = url;
  link.download = filename;
  document.body.appendChild(link);
  link.click();
  document.body.removeChild(link);
  window.URL.revokeObjectURL(url);

  return { success: true };
};

export const shareFile = async (image, user, options = {}) => {
  const scope = options.scope || 'public';
  const code = options.code || '';
  const filename = image.file_name || image.name;
  const payload = {
    token: user.token,
    user: user.username,
    md5: image.md5,
    filename,
    scope
  };
  if (scope === 'link' && code) {
    payload.code = code;
  }
  const response = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.SHARE}?cmd=create`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(payload)
  });

  const data = await response.json();
  if (data.code !== 0) {
    throw new Error(data.msg || '????');
  }
  return data;
};

export const cancelShareFile = async (image, user, options = {}) => {
  const filename = image.file_name || image.name;
  const hasScope = Object.prototype.hasOwnProperty.call(options, 'scope');
  const payload = {
    token: user.token,
    user: user.username,
    md5: image.md5,
    filename
  };
  if (hasScope) payload.scope = options.scope;
  else payload.scope = 'public';
  const response = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.SHARE}?cmd=cancel`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(payload)
  });

  const data = await response.json();
  if (data.code !== 0) {
    throw new Error(data.msg || '??????');
  }
  return data;
};

export const deleteImage = async (image, user) => {
  const filename = image.file_name || image.name;
  const response = await fetch(`${API_CONFIG.BASE_URL}${API_CONFIG.ENDPOINTS.FILE}?cmd=delete`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      token: user.token,
      user: user.username,
      md5: image.md5,
      filename
    })
  });

  const data = await response.json();
  if (data.code !== 0) {
    throw new Error(data.msg || '????');
  }
  return data;
};
