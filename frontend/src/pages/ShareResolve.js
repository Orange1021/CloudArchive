import React, { useCallback, useEffect, useMemo, useState } from 'react';
import { Alert, Button, Card, Descriptions, Input, Space, Tag, message } from 'antd';
import { useNavigate, useParams, useSearchParams } from 'react-router-dom';
import { resolveShare, saveSharedFile } from '../services/share';
import { downloadFile } from '../services/images';
import { API_CONFIG } from '../config';
import { useAuth } from '../contexts/AuthContext';

const ShareResolve = () => {
  const { shareId } = useParams();
  const [searchParams, setSearchParams] = useSearchParams();
  const [code, setCode] = useState(searchParams.get('code') || '');
  const [loading, setLoading] = useState(false);
  const [file, setFile] = useState(null);
  const [error, setError] = useState('');
  const { user } = useAuth();
  const navigate = useNavigate();

  const normalized = useMemo(() => {
    if (!file) return null;
    return {
      ...file,
      user: file.owner || file.user,
      name: file.file_name || file.name,
      url: file.url ? file.url.replace(API_CONFIG.STORAGE_URL, API_CONFIG.BASE_URL) : ''
    };
  }, [file]);

  const doResolve = useCallback(async (nextCode = '', syncUrl = true) => {
    setLoading(true);
    setError('');

    try {
      const cleanedCode = (nextCode || '').trim();
      const data = await resolveShare(shareId, cleanedCode);
      setFile(data);

      if (syncUrl) {
        if (cleanedCode) {
          setSearchParams({ code: cleanedCode });
        } else {
          setSearchParams({});
        }
      }
    } catch (e) {
      setFile(null);
      setError(e.message || '分享链接无效');
    } finally {
      setLoading(false);
    }
  }, [shareId, setSearchParams]);

  useEffect(() => {
    const urlCode = searchParams.get('code') || '';
    setCode(urlCode);
    if (shareId) {
      doResolve(urlCode, false);
    }
  }, [shareId, searchParams, doResolve]);

  const requireLogin = () => {
    if (!user || !user.token) {
      message.warning('请先登录后再操作');
      const redirect = `${window.location.pathname}${window.location.search}`;
      navigate(`/login?redirect=${encodeURIComponent(redirect)}`);
      return true;
    }
    return false;
  };

  const handleDownload = async () => {
    if (!normalized || requireLogin()) return;
    try {
      await downloadFile(normalized, user);
    } catch (e) {
      message.error(`下载失败：${e.message || ''}`);
    }
  };

  const handleSave = async () => {
    if (!normalized || requireLogin()) return;
    try {
      await saveSharedFile(normalized, user);
      message.success('转存成功');
    } catch (e) {
      message.error(`转存失败：${e.message || ''}`);
    }
  };

  return (
    <Card title="分享链接解析">
      <Space direction="vertical" style={{ width: '100%' }} size="middle">
        <div>
          <div style={{ marginBottom: 8 }}>分享 ID</div>
          <Input value={shareId || ''} disabled />
        </div>

        <div>
          <div style={{ marginBottom: 8 }}>提取码（私链必填）</div>
          <Space.Compact style={{ width: '100%' }}>
            <Input
              value={code}
              onChange={(e) => setCode(e.target.value)}
              placeholder="可为空（公开分享）"
            />
            <Button type="primary" loading={loading} onClick={() => doResolve(code, true)}>
              解析
            </Button>
          </Space.Compact>
        </div>

        {error ? <Alert type="error" message={error} /> : null}

        {normalized ? (
          <Card size="small" title="分享内容">
            <Descriptions column={1} size="small">
              <Descriptions.Item label="文件名">{normalized.file_name || normalized.name}</Descriptions.Item>
              <Descriptions.Item label="分享者">{normalized.owner || normalized.user}</Descriptions.Item>
              <Descriptions.Item label="类型">{(normalized.type || '').toUpperCase()}</Descriptions.Item>
              <Descriptions.Item label="范围">
                <Tag color={normalized.scope === 'link' ? 'orange' : 'green'}>
                  {normalized.scope}
                </Tag>
              </Descriptions.Item>
            </Descriptions>
            <Space>
              <Button type="primary" onClick={handleDownload}>下载</Button>
              <Button onClick={handleSave}>转存到我的文件</Button>
            </Space>
          </Card>
        ) : null}
      </Space>
    </Card>
  );
};

export default ShareResolve;
