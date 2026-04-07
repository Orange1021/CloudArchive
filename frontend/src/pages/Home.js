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

const IMAGE_TYPES = ['png', 'jpg', 'jpeg', 'gif', 'bmp', 'webp', 'svg'];

const formatSize = (bytes) => {
  if (!bytes || bytes === 0) return '0 B';
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`;
  if (bytes < 1024 * 1024 * 1024) return `${(bytes / 1024 / 1024).toFixed(2)} MB`;
  return `${(bytes / 1024 / 1024 / 1024).toFixed(2)} GB`;
};

const isImageType = (type) => {
  if (!type) return false;
  return IMAGE_TYPES.includes(type.toLowerCase());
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
  const [apiKeyLoaded, setApiKeyLoaded] = useState('');
  const [rebuilding, setRebuilding] = useState(false);
  const { user, logout } = useAuth();

  const fetchDashboardData = useCallback(async () => {
    try {
      const files = await fetchUserImages(user);
      const totalDownloads = files.reduce((sum, f) => sum + (f.pv || 0), 0);
      const totalShares = files.filter((f) => f.share_status === 1).length;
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
        .map((f) => ({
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
      console.error('Failed to load dashboard data', error);
      if (error.tokenExpired) {
        message.error('Login expired, please sign in again');
        logout();
        return;
      }
      message.error('Failed to load dashboard data');
    }
  }, [user, logout]);

  useEffect(() => {
    if (user && user.token) {
      fetchDashboardData();
      fetchApiKey(user)
        .then((key) => {
          if (key) {
            setApiKeyInput(key);
            setApiKeySaved(true);
            setApiKeyLoaded(key);
          }
        })
        .catch((err) => {
          if (err.tokenExpired) {
            message.error('Login expired, please sign in again');
            logout();
          }
        });
    }
  }, [user, fetchDashboardData, logout]);

  const handleDownload = async (item) => {
    try {
      await downloadFile(item, user);
    } catch (e) {
      message.error(`Download failed: ${e.message || 'Unknown error'}`);
    }
  };

  const handleShare = async (item) => {
    try {
      await shareFile(item, user);
      message.success('Shared');
      fetchDashboardData();
    } catch (error) {
      message.error('Share failed');
    }
  };

  const handleCancelShare = async (item) => {
    try {
      await cancelShareFile(item, user);
      message.success('Share canceled');
      fetchDashboardData();
    } catch (error) {
      message.error('Cancel share failed');
    }
  };

  const handleLinkShare = async (item) => {
    const inputCode = window.prompt('Optional: input extraction code (blank for auto generated)', '');
    if (inputCode === null) return;

    try {
      const customCode = (inputCode || '').trim();
      const data = await shareFile(item, user, { scope: 'link', code: customCode });
      const shareCode = data.share_code || customCode || '';
      const link = buildShareLink(data.share_id, shareCode);
      try {
        await navigator.clipboard.writeText(link);
      } catch (_) {}

      Modal.info({
        title: 'Private link created',
        content: `Link: ${link}${shareCode ? `  Code: ${shareCode}` : ''}`
      });
    } catch (error) {
      message.error('Private link share failed');
    }
  };

  const handleDelete = async (item) => {
    try {
      await deleteImage(item, user);
      message.success('Deleted');
      fetchDashboardData();
    } catch (error) {
      message.error('Delete failed');
    }
  };

  const handleSaveApiKey = async () => {
    if (!apiKeyInput.trim()) {
      message.warning('Please input API key');
      return;
    }
    try {
      await saveApiKey(apiKeyInput.trim(), user);
      setApiKeySaved(true);
      setApiKeyLoaded(apiKeyInput.trim());
      message.success('API key saved');
    } catch (error) {
      if (error.tokenExpired) {
        message.error('Login expired, please sign in again');
        logout();
        return;
      }
      message.error(`Save failed: ${error.message || 'Unknown error'}`);
    }
  };

  const handleClearApiKey = async () => {
    try {
      await saveApiKey('', user);
      setApiKeyInput('');
      setApiKeySaved(false);
      setApiKeyLoaded('');
      message.info('API key cleared');
    } catch (error) {
      if (error.tokenExpired) {
        message.error('Login expired, please sign in again');
        logout();
        return;
      }
      message.error(`Clear failed: ${error.message || 'Unknown error'}`);
    }
  };

  const handleAiSearch = async () => {
    if (!searchQuery.trim()) {
      message.warning('Please input search query');
      return;
    }
    setSearching(true);
    try {
      const data = await aiSearch(searchQuery, user, apiKeyLoaded);
      setSearchResults(data.files || []);
      if (!data.files || data.files.length === 0) {
        message.info('No matched files');
      }
    } catch (error) {
      if (error.tokenExpired) {
        message.error('Login expired, please sign in again');
        logout();
        return;
      }
      message.error(`AI search failed: ${error.message || 'Unknown error'}`);
    } finally {
      setSearching(false);
    }
  };

  const handleRebuildDescriptions = async () => {
    setRebuilding(true);
    try {
      const files = await fetchUserImages(user);
      const imageFiles = files.filter((f) => isImageType(f.type));
      let success = 0;

      for (const f of imageFiles) {
        try {
          await describeFileByMd5(f.md5, f.file_name || f.name, f.type, user, apiKeyLoaded);
          success++;
        } catch (e) {
          console.warn('describe failed for', f.md5, e);
        }
      }

      await rebuildIndex(user);
      message.success(`AI descriptions rebuilt: ${success}/${imageFiles.length}`);
    } catch (error) {
      if (error.tokenExpired) {
        message.error('Login expired, please sign in again');
        logout();
        return;
      }
      message.error(`Rebuild failed: ${error.message || 'Unknown error'}`);
    } finally {
      setRebuilding(false);
    }
  };

  return (
    <div>
      <StyledCard title="AI Search" style={{ marginBottom: 24 }}>
        <div style={{ marginBottom: 16 }}>
          <div style={{ display: 'flex', gap: 8, alignItems: 'center' }}>
            <Input.Password
              placeholder="Input API key (sk-...)"
              value={apiKeyInput}
              onChange={(e) => {
                setApiKeyInput(e.target.value);
                setApiKeySaved(false);
              }}
              style={{ flex: 1 }}
              visibilityToggle
            />
            <Button type="primary" onClick={handleSaveApiKey} disabled={apiKeySaved && apiKeyInput === apiKeyLoaded}>
              {apiKeySaved ? 'Saved' : 'Save'}
            </Button>
            {apiKeySaved && <Button onClick={handleClearApiKey}>Clear</Button>}
          </div>
          <div style={{ color: '#888', fontSize: 12, marginTop: 4 }}>
            API key is used for generating AI descriptions and semantic retrieval for your files.
          </div>
        </div>

        <div style={{ display: 'flex', gap: 8 }}>
          <Input.Search
            placeholder="Describe the file you want to find..."
            enterButton={
              <>
                <SearchOutlined /> Search
              </>
            }
            size="large"
            value={searchQuery}
            onChange={(e) => setSearchQuery(e.target.value)}
            onSearch={handleAiSearch}
            loading={searching}
            allowClear
            disabled={!apiKeySaved}
            style={{ flex: 1 }}
          />
          <Button size="large" onClick={handleRebuildDescriptions} loading={rebuilding} disabled={!apiKeySaved}>
            {rebuilding ? 'Rebuilding...' : 'Rebuild AI Descriptions'}
          </Button>
        </div>

        {searching && (
          <div style={{ textAlign: 'center', marginTop: 16 }}>
            <Spin tip="Searching..." />
          </div>
        )}

        {searchResults !== null && !searching && (
          <div style={{ marginTop: 16 }}>
            {searchResults.length === 0 ? (
              <Empty description="No matched files" />
            ) : (
              <List
                dataSource={searchResults}
                renderItem={(item) => (
                  <div
                    className="search-item"
                    key={item.md5}
                    style={{
                      display: 'flex',
                      alignItems: 'center',
                      padding: '12px 0',
                      borderBottom: '1px solid #f0f0f0'
                    }}
                  >
                    <div
                      style={{
                        width: 60,
                        height: 60,
                        marginRight: 16,
                        borderRadius: 4,
                        overflow: 'hidden',
                        background: '#f5f5f5',
                        display: 'flex',
                        alignItems: 'center',
                        justifyContent: 'center'
                      }}
                    >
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
                      Match {(Math.max(0, item.score) * 100).toFixed(1)}%
                    </Tag>
                    <Button
                      type="link"
                      icon={<DownloadOutlined />}
                      onClick={() =>
                        handleDownload({
                          ...item,
                          file_name: item.filename || item.file_name,
                          name: item.filename || item.file_name
                        })
                      }
                    >
                      Download
                    </Button>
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
            <Statistic title="Total Files" value={stats.totalFiles} prefix={<FileOutlined />} />
          </StyledCard>
        </Col>
        <Col xs={24} sm={12} md={6}>
          <StyledCard>
            <Statistic title="Total Downloads" value={stats.totalDownloads} prefix={<DownloadOutlined />} />
          </StyledCard>
        </Col>
        <Col xs={24} sm={12} md={6}>
          <StyledCard>
            <Statistic title="Shared Files" value={stats.totalShares} prefix={<ShareAltOutlined />} />
          </StyledCard>
        </Col>
        <Col xs={24} sm={12} md={6}>
          <StyledCard>
            <Statistic title="Storage Used" value={stats.storageUsed} prefix={<CloudUploadOutlined />} />
          </StyledCard>
        </Col>
      </Row>

      <StyledCard title="Recent Uploads">
        <List
          itemLayout="horizontal"
          dataSource={recentFiles}
          locale={{ emptyText: 'No files yet' }}
          renderItem={(item) => (
            <List.Item
              actions={[
                item.share_status === 1 ? (
                  <Button type="link" icon={<ShareAltOutlined />} onClick={() => handleCancelShare(item)} style={{ color: '#52c41a' }}>
                    Cancel Share
                  </Button>
                ) : (
                  <Button type="link" icon={<ShareAltOutlined />} onClick={() => handleShare(item)}>
                    Share
                  </Button>
                ),
                <Button type="link" icon={<LinkOutlined />} onClick={() => handleLinkShare(item)}>
                  Private Link
                </Button>,
                <Button type="link" icon={<DownloadOutlined />} onClick={() => handleDownload(item)}>
                  Download
                </Button>,
                <Button type="link" danger icon={<DeleteOutlined />} onClick={() => handleDelete(item)}>
                  Delete
                </Button>
              ]}
            >
              <List.Item.Meta
                avatar={
                  isImageType(item.type) && item.url ? (
                    <Avatar src={item.url} shape="square" />
                  ) : (
                    <Avatar icon={<FileOutlined />} shape="square" />
                  )
                }
                title={item.name}
                description={`Upload: ${item.uploadTime || '-'} | Size: ${item.size}`}
              />
            </List.Item>
          )}
        />
      </StyledCard>
    </div>
  );
};

export default Home;
