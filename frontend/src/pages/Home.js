import React, { useState, useEffect, useCallback } from 'react';
import { Row, Col, Card, Statistic, List, Avatar, Button, message, Input, Modal, Tag, Empty, Spin } from 'antd';
import {
  CloudUploadOutlined,
  FileOutlined,
  DownloadOutlined,
  ShareAltOutlined,
  LinkOutlined,
  DeleteOutlined,
  SearchOutlined
} from '@ant-design/icons';
import styled from '@emotion/styled';
import { useAuth } from '../contexts/AuthContext';
import { fetchUserImages, shareFile, cancelShareFile, deleteImage, downloadFile } from '../services/images';
import { buildShareLink } from '../services/share';
import { aiSearch, fetchApiKey, saveApiKey, describeFileByMd5, rebuildIndex } from '../services/ai';

const StyledCard = styled(Card)`
  margin-bottom: 24px;
  .ant-card-head {
    border-bottom: none;
  }
`;

const formatSize = (bytes) => {
  if (!bytes || bytes === 0) return '0 B';
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`;
  if (bytes < 1024 * 1024 * 1024) return `${(bytes / 1024 / 1024).toFixed(2)} MB`;
  return `${(bytes / 1024 / 1024 / 1024).toFixed(2)} GB`;
};

const Home = () => {
  const [stats, setStats] = useState({
    totalFiles: 0,
    totalDownloads: 0,
    totalShares: 0,
    storageUsed: '0 B'
  });
  const [recentFiles, setRecentFiles] = useState([]);
  const [searchQuery, setSearchQuery] = useState('');
  const [searchResults, setSearchResults] = useState(null);
  const [searching, setSearching] = useState(false);
  const [apiKeyInput, setApiKeyInput] = useState('');
  const [apiKeySaved, setApiKeySaved] = useState(false);
  const [apiKeyLoaded, setApiKeyLoaded] = useState('');  // 璁板綍浠庡悗绔姞杞界殑 key
  const [rebuilding, setRebuilding] = useState(false);
  const { user, logout } = useAuth();
  const fetchDashboardData = useCallback(async () => {
    try {
      const files = await fetchUserImages(user);

      const totalDownloads = files.reduce((sum, f) => sum + (f.pv || 0), 0);
      const totalShares = files.filter(f => f.share_status === 1).length;
      const totalSize = files.reduce((sum, f) => sum + (f.size || 0), 0);

      setStats({
        totalFiles: files.length,
        totalDownloads,
        totalShares,
        storageUsed: formatSize(totalSize)
      });

      const recent = files
        .sort((a, b) => new Date(b.create_time) - new Date(a.create_time))
        .slice(0, 5)
        .map(f => ({
          id: f.md5,
          md5: f.md5,
          file_name: f.file_name || f.name,
          name: f.file_name || f.name,
          type: f.type,
          uploadTime: f.create_time,
          size: formatSize(f.size),
          url: f.url,
          share_status: f.share_status
        }));
      setRecentFiles(recent);
    } catch (error) {
      console.error('鑾峰彇鏁版嵁澶辫触锛?', error);
      if (error.tokenExpired) {
        message.error('鐧诲綍宸茶繃鏈燂紝璇烽噸鏂扮櫥褰?');
        logout();
        return;
      }
      message.error('鏃犳硶鍔犺浇浠〃鐩樻暟鎹?');
    }
  }, [user, logout]);

  useEffect(() => {
    if (user && user.token) {
      fetchDashboardData();
      fetchApiKey(user).then(key => {
        if (key) {
          setApiKeyInput(key);
          setApiKeySaved(true);
          setApiKeyLoaded(key);
        }
      }).catch(err => {
        if (err.tokenExpired) {
          message.error('登录已过期，请重新登录');
          logout();
        }
      });
    }
  }, [user, fetchDashboardData, logout]);

  const handleDownload = async (item) => {
    try {
      await downloadFile(item, user);
    } catch (e) {
      message.error('涓嬭浇澶辫触锛?' + e.message);
    }
  };

  const handleShare = async (item) => {
    try {
      await shareFile(item, user);
      message.success('鍒嗕韩鎴愬姛锛?');
      fetchDashboardData();
    } catch (error) {
      message.error('鍒嗕韩澶辫触锛?');
    }
  };

  const handleCancelShare = async (item) => {
    try {
      await cancelShareFile(item, user);
      message.success('鍙栨秷鍒嗕韩鎴愬姛锛?');
      fetchDashboardData();
    } catch (error) {
      message.error('鍙栨秷鍒嗕韩澶辫触锛?');
    }
  };

  const handleLinkShare = async (item) => {
    const inputCode = window.prompt('可选：输入提取码（留空自动生成）', '');
    if (inputCode === null) return;
    try {
      const customCode = (inputCode || '').trim();
      const data = await shareFile(item, user, { scope: 'link', code: customCode });
      const shareCode = data.share_code || customCode || '';
      const link = buildShareLink(data.share_id, shareCode);
      try { await navigator.clipboard.writeText(link); } catch (_) {}
      Modal.info({
        title: '私链分享已创建',
        content: `链接：${link}${shareCode ? `  提取码：${shareCode}` : ''}`
      });
    } catch (error) {
      message.error('私链分享失败');
    }
  };

  const handleDelete = async (item) => {
    try {
      await deleteImage(item, user);
      message.success('鍒犻櫎鎴愬姛锛?');
      fetchDashboardData();
    } catch (error) {
      message.error('鍒犻櫎澶辫触锛?');
    }
  };

  const handleSaveApiKey = async () => {
    if (!apiKeyInput.trim()) {
      message.warning('璇疯緭鍏?API Key');
      return;
    }
    try {
      await saveApiKey(apiKeyInput.trim(), user);
      setApiKeySaved(true);
      setApiKeyLoaded(apiKeyInput.trim());
      message.success('API Key 宸蹭繚瀛?');
    } catch (error) {
      if (error.tokenExpired) {
        message.error('鐧诲綍宸茶繃鏈燂紝璇烽噸鏂扮櫥褰?');
        logout();
        return;
      }
      message.error('淇濆瓨澶辫触锛?' + (error.message || '鏈煡閿欒'));
    }
  };

  const handleClearApiKey = async () => {
    try {
      await saveApiKey('', user);
      setApiKeyInput('');
      setApiKeySaved(false);
      setApiKeyLoaded('');
      message.info('API Key 宸叉竻闄?');
    } catch (error) {
      if (error.tokenExpired) {
        message.error('鐧诲綍宸茶繃鏈燂紝璇烽噸鏂扮櫥褰?');
        logout();
        return;
      }
      message.error('娓呴櫎澶辫触锛?' + (error.message || '鏈煡閿欒'));
    }
  };

  const handleAiSearch = async () => {
    if (!searchQuery.trim()) {
      message.warning('璇疯緭鍏ユ悳绱㈠唴瀹?');
      return;
    }
    setSearching(true);
    try {
      const data = await aiSearch(searchQuery, user, apiKeyLoaded);
      setSearchResults(data.files || []);
      if (!data.files || data.files.length === 0) {
        message.info('鏈壘鍒板尮閰嶇殑鏂囦欢');
      }
    } catch (error) {
      if (error.tokenExpired) {
        message.error('鐧诲綍宸茶繃鏈燂紝璇烽噸鏂扮櫥褰?');
        logout();
        return;
      }
      message.error('AI 鎼滅储澶辫触锛?' + (error.message || '鏈煡閿欒'));
    } finally {
      setSearching(false);
    }
  };

  const isImageType = (type) => {
    if (!type) return false;
    return ['png','jpg','jpeg','gif','bmp','webp','svg'].includes(type.toLowerCase());
  };

  const handleRebuildDescriptions = async () => {
    setRebuilding(true);
    try {
      const files = await fetchUserImages(user);
      let success = 0;
      for (const f of files) {
        try {
          await describeFileByMd5(f.md5, f.file_name || f.name, f.type, user, apiKeyLoaded);
          success++;
        } catch (e) {
          console.warn('describe failed for', f.md5, e);
        }
      }
      await rebuildIndex(user);
      message.success(`AI 描述重建完成：${success}/${files.length} 个文件`);
    } catch (error) {
      if (error.tokenExpired) {
        message.error('鐧诲綍宸茶繃鏈燂紝璇烽噸鏂扮櫥褰?');
        logout();
        return;
      }
      message.error('閲嶅缓澶辫触锛?' + (error.message || '鏈煡閿欒'));
    } finally {
      setRebuilding(false);
    }
  };

  return (
    <div>
      <StyledCard title="AI 鏅鸿兘鎼滅储" style={{ marginBottom: 24 }}>
        <div style={{ marginBottom: 16 }}>
          <div style={{ display: 'flex', gap: 8, alignItems: 'center' }}>
            <Input.Password
              placeholder="请输入 API Key（sk-...）"
              value={apiKeyInput}
              onChange={(e) => { setApiKeyInput(e.target.value); setApiKeySaved(false); }}
              style={{ flex: 1 }}
              visibilityToggle
            />
            <Button type="primary" onClick={handleSaveApiKey} disabled={apiKeySaved && apiKeyInput === apiKeyLoaded}>
              {apiKeySaved ? '已保存' : '保存'}
            </Button>
            {apiKeySaved && (
              <Button onClick={handleClearApiKey}>娓呴櫎</Button>
            )}
          </div>
          <div style={{ color: '#888', fontSize: 12, marginTop: 4 }}>
            API Key 浠呬繚瀛樺湪娴忚鍣ㄦ湰鍦帮紝涓嶄細涓婁紶鍒版湇鍔″櫒瀛樺偍銆傜敤浜庤皟鐢ㄩ樋閲岀櫨鐐?AI 鏈嶅姟鐢熸垚鏂囦欢鎻忚堪鍜岃涔夋悳绱€?          </div>
        </div>
        <div style={{ display: 'flex', gap: 8 }}>
          <Input.Search
            placeholder="鎻忚堪浣犳兂鎵剧殑鏂囦欢锛屼緥濡傦細绾㈣壊娌欏彂涓婄殑鐚€佷笂鍛ㄧ殑鎶ュ憡..."
            enterButton={<><SearchOutlined /> 鎼滅储</>}
            size="large"
            value={searchQuery}
            onChange={(e) => setSearchQuery(e.target.value)}
            onSearch={handleAiSearch}
            loading={searching}
            allowClear
            disabled={!apiKeySaved}
            style={{ flex: 1 }}
          />
          <Button
            size="large"
            onClick={handleRebuildDescriptions}
            loading={rebuilding}
            disabled={!apiKeySaved}
          >
            {rebuilding ? '鐢熸垚涓?..' : '閲嶅缓 AI 鎻忚堪'}
          </Button>
        </div>
        {searching && <div style={{ textAlign: 'center', marginTop: 16 }}><Spin tip="AI 鎼滅储涓?.." /></div>}
        {searchResults !== null && !searching && (
          <div style={{ marginTop: 16 }}>
            {searchResults.length === 0 ? (
              <Empty description="鏈壘鍒板尮閰嶇殑鏂囦欢" />
            ) : (
              <List
                dataSource={searchResults}
                renderItem={item => (
                  <div className="search-item" key={item.md5} style={{ display: 'flex', alignItems: 'center', padding: '12px 0', borderBottom: '1px solid #f0f0f0' }}>
                    <div style={{ width: 60, height: 60, marginRight: 16, borderRadius: 4, overflow: 'hidden', background: '#f5f5f5', display: 'flex', alignItems: 'center', justifyContent: 'center' }}>
                      {isImageType(item.type) && item.url ? (
                        <img src={item.url} alt={item.filename} style={{ maxWidth: '100%', maxHeight: '100%', objectFit: 'cover' }} />
                      ) : (
                        <FileOutlined style={{ fontSize: 24, color: '#999' }} />
                      )}
                    </div>
                    <div style={{ flex: 1 }}>
                      <div style={{ fontWeight: 500 }}>{item.filename}</div>
                      <div style={{ color: '#888', fontSize: 12, marginTop: 4 }}>{item.description}</div>
                    </div>
                    <Tag color={item.score >= 0.6 ? 'green' : item.score >= 0.4 ? 'blue' : 'orange'} style={{ marginLeft: 12 }}>
                      鐩镐技搴?{(Math.max(0, item.score) * 100).toFixed(1)}%
                    </Tag>
                    {item.url && (
                      <Button
                        type="link"
                        icon={<DownloadOutlined />}
                        onClick={() => handleDownload({
                          ...item,
                          file_name: item.filename || item.file_name,
                          name: item.filename || item.file_name
                        })}
                      >
                        涓嬭浇
                      </Button>
                    )}
                  </div>
                )}
              />
            )}
          </div>
        )}
      </StyledCard>

      <Row gutter={24}>
        <Col xs={24} sm={12} md={6}>
          <StyledCard>
            <Statistic
              title="鎬绘枃浠舵暟"
              value={stats.totalFiles}
              prefix={<FileOutlined />}
            />
          </StyledCard>
        </Col>
        <Col xs={24} sm={12} md={6}>
          <StyledCard>
            <Statistic
              title="总下载次数"
              value={stats.totalDownloads}
              prefix={<DownloadOutlined />}
            />
          </StyledCard>
        </Col>
        <Col xs={24} sm={12} md={6}>
          <StyledCard>
            <Statistic
              title="已分享文件"
              value={stats.totalShares}
              prefix={<ShareAltOutlined />}
            />
          </StyledCard>
        </Col>
        <Col xs={24} sm={12} md={6}>
          <StyledCard>
            <Statistic
              title="瀛樺偍绌洪棿浣跨敤"
              value={stats.storageUsed}
              prefix={<CloudUploadOutlined />}
            />
          </StyledCard>
        </Col>
      </Row>

      <StyledCard title="最近上传">
        <List
          itemLayout="horizontal"
          dataSource={recentFiles}
          locale={{ emptyText: '鏆傛棤鏂囦欢' }}
          renderItem={item => (
            <List.Item
              actions={[
                item.share_status === 1 ? (
                  <Button type="link" icon={<ShareAltOutlined />} onClick={() => handleCancelShare(item)} style={{ color: '#52c41a' }}>
                    宸插垎浜?                  </Button>
                ) : (
                  <Button type="link" icon={<ShareAltOutlined />} onClick={() => handleShare(item)}>
                    鍒嗕韩
                  </Button>
                ),
                <Button type="link" icon={<LinkOutlined />} onClick={() => handleLinkShare(item)}>
                  私链
                </Button>,
                <Button type="link" icon={<DownloadOutlined />} onClick={() => handleDownload(item)}>
                  涓嬭浇
                </Button>,
                <Button type="link" danger icon={<DeleteOutlined />} onClick={() => handleDelete(item)}>
                  鍒犻櫎
                </Button>
              ]}
            >
              <List.Item.Meta
                avatar={
                  ['png','jpg','jpeg','gif','bmp','webp','svg'].includes((item.type || '').toLowerCase())
                    ? <Avatar src={item.url} shape="square" />
                    : <Avatar icon={<FileOutlined />} shape="square" />
                }
                title={item.name}
                description={`上传时间：${item.uploadTime || '-'} | 大小：${item.size}`}
              />
            </List.Item>
          )}
        />
      </StyledCard>
    </div>
  );
};

export default Home;



