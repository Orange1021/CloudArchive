import React, { useState, useEffect, useCallback } from 'react';
import { Upload, Card, Table, message, Button, Tooltip, Space, Progress, Modal } from 'antd';
import {
  UploadOutlined,
  ShareAltOutlined,
  DeleteOutlined,
  DownloadOutlined,
  FileOutlined,
  FilePdfOutlined,
  FileWordOutlined,
  FileExcelOutlined,
  FileZipOutlined,
  FileTextOutlined,
  CheckCircleOutlined,
  LinkOutlined,
} from '@ant-design/icons';
import styled from '@emotion/styled';
import { useAuth } from '../contexts/AuthContext';
import { fetchUserImages, uploadImage, deleteImage, shareFile, cancelShareFile, downloadFile } from '../services/images';
import { buildShareLink } from '../services/share';
import { describeFile } from '../services/ai';

const UploadCard = styled(Card)`
  width: 100%;
  margin-bottom: 24px;
  .ant-upload-select {
    width: 100%;
    height: 160px;
  }
`;

const getFileIcon = (type) => {
  if (!type) return <FileOutlined />;
  const t = type.toLowerCase();
  if (t === 'pdf') return <FilePdfOutlined style={{ color: '#e53935' }} />;
  if (['doc', 'docx'].includes(t)) return <FileWordOutlined style={{ color: '#1976d2' }} />;
  if (['xls', 'xlsx'].includes(t)) return <FileExcelOutlined style={{ color: '#2e7d32' }} />;
  if (['zip', 'rar', '7z', 'tar', 'gz'].includes(t)) return <FileZipOutlined style={{ color: '#f57c00' }} />;
  if (['txt', 'md', 'log'].includes(t)) return <FileTextOutlined style={{ color: '#546e7a' }} />;
  return <FileOutlined />;
};

const FileList = () => {
  const [files, setFiles] = useState([]);
  const [uploading, setUploading] = useState(false);
  const [uploadProgress, setUploadProgress] = useState(0);
  const { user, logout } = useAuth();
  const uploadingRef = React.useRef(false);

  const fetchFiles = useCallback(async () => {
    try {
      const data = await fetchUserImages(user);
      // 杩囨护鍑洪潪鍥剧墖鏂囦欢
      const imageExts = ['png', 'jpg', 'jpeg', 'gif', 'bmp', 'webp', 'svg', 'ico'];
      const nonImageFiles = data.filter(f => {
        const ext = (f.type || '').toLowerCase();
        return !imageExts.includes(ext);
      });
      setFiles(nonImageFiles);
    } catch (error) {
      console.error('鑾峰彇鏂囦欢鍒楄〃閿欒锛?', error);
      if (error.tokenExpired) {
        message.error('鐧诲綍宸茶繃鏈燂紝璇烽噸鏂扮櫥褰?');
        logout();
        return;
      }
      message.error('鑾峰彇鏂囦欢鍒楄〃澶辫触锛岃妫€鏌ョ綉缁滆繛鎺?');
    }
  }, [user, logout]);

  const handleUpload = async (file) => {
    // 浣跨敤 ref 鍚屾鍒ゆ柇锛岄槻姝㈠紓姝ョ姸鎬佹洿鏂板鑷寸殑閲嶅瑙﹀彂
    if (uploadingRef.current) return;
    uploadingRef.current = true;
    try {
      setUploading(true);
      setUploadProgress(0);
      await uploadImage(file, user, (progress) => {
        setUploadProgress(progress);
      });
      message.success('涓婁紶鎴愬姛锛?');
      describeFile(file, user).catch(() => {});
      fetchFiles();
    } catch (error) {
      console.error('涓婁紶閿欒锛?', error);
      message.error('涓婁紶澶辫触锛?');
    } finally {
      uploadingRef.current = false;
      setUploading(false);
      setUploadProgress(0);
    }
  };

  const handleDelete = async (record) => {
    try {
      await deleteImage(record, user);
      message.success('鍒犻櫎鎴愬姛锛?');
      fetchFiles();
    } catch (error) {
      console.error('鍒犻櫎閿欒锛?', error);
      message.error('鍒犻櫎澶辫触锛?');
    }
  };

  const handleShare = async (record) => {
    try {
      await shareFile(record, user);
      message.success('鍒嗕韩鎴愬姛锛?');
      fetchFiles();
    } catch (error) {
      console.error('鍒嗕韩閿欒锛?', error);
      message.error('鍒嗕韩澶辫触锛?');
    }
  };

  const handleCancelShare = async (record) => {
    try {
      await cancelShareFile(record, user);
      message.success('鍙栨秷鍒嗕韩鎴愬姛锛?');
      fetchFiles();
    } catch (error) {
      console.error('鍙栨秷鍒嗕韩閿欒锛?', error);
      message.error('鍙栨秷鍒嗕韩澶辫触锛?');
    }
  };

  const handleLinkShare = async (record) => {
    const inputCode = window.prompt('可选：输入提取码（留空自动生成）', '');
    if (inputCode === null) return;
    try {
      const customCode = (inputCode || '').trim();
      const data = await shareFile(record, user, { scope: 'link', code: customCode });
      const shareCode = data.share_code || customCode || '';
      const link = buildShareLink(data.share_id, shareCode);
      try { await navigator.clipboard.writeText(link); } catch (_) {}
      Modal.info({
        title: '私链分享已创建',
        content: `链接：${link}${shareCode ? `  提取码：${shareCode}` : ''}`
      });
    } catch (error) {
      console.error('私链分享错误:', error);
      message.error('私链分享失败');
    }
  };

  const handleDownload = async (record) => {
    try {
      await downloadFile(record, user);
    } catch (e) {
      message.error('涓嬭浇澶辫触锛?' + e.message);
    }
  };

  useEffect(() => {
    if (user && user.token) {
      fetchFiles();
    }
  }, [fetchFiles, user]);

  const columns = [
    {
      title: '文件名',
      dataIndex: 'file_name',
      key: 'file_name',
      render: (text, record) => (
        <Space>
          {getFileIcon(record.type)}
          <span>{text}</span>
        </Space>
      ),
    },
    {
      title: '绫诲瀷',
      dataIndex: 'type',
      key: 'type',
      width: 80,
      render: (t) => (t || '').toUpperCase(),
    },
    {
      title: '澶у皬',
      dataIndex: 'size',
      key: 'size',
      width: 100,
      render: (size) => {
        if (!size) return '-';
        if (size < 1024) return `${size} B`;
        if (size < 1024 * 1024) return `${(size / 1024).toFixed(1)} KB`;
        return `${(size / 1024 / 1024).toFixed(2)} MB`;
      },
    },
    {
      title: '涓婁紶鏃堕棿',
      dataIndex: 'create_time',
      key: 'create_time',
      width: 180,
    },
    {
      title: '涓嬭浇娆℃暟',
      dataIndex: 'pv',
      key: 'pv',
      width: 90,
    },
    {
      title: '鎿嶄綔',
      key: 'action',
      width: 200,
      render: (_, record) => (
        <Space>
          {record.share_status === 1 ? (
            <Tooltip title="鐐瑰嚮鍙栨秷鍒嗕韩">
              <Button type="text" icon={<CheckCircleOutlined style={{ color: '#52c41a' }} />} onClick={() => handleCancelShare(record)} />
            </Tooltip>
          ) : (
            <Tooltip title="鍒嗕韩">
              <Button type="text" icon={<ShareAltOutlined />} onClick={() => handleShare(record)} />
            </Tooltip>
          )}
          <Tooltip title="涓嬭浇">
            <Button type="text" icon={<DownloadOutlined />} onClick={() => handleDownload(record)} />
          </Tooltip>
          <Tooltip title="私链分享">
            <Button type="text" icon={<LinkOutlined />} onClick={() => handleLinkShare(record)} />
          </Tooltip>
          <Tooltip title="鍒犻櫎">
            <Button type="text" danger icon={<DeleteOutlined />} onClick={() => handleDelete(record)} />
          </Tooltip>
        </Space>
      ),
    },
  ];

  return (
    <div>
      <UploadCard>
        <Upload.Dragger
          showUploadList={false}
          disabled={uploading}
          beforeUpload={(file) => {
            handleUpload(file);
            return false;
          }}
        >
          <p><UploadOutlined style={{ fontSize: 32, color: '#4CAF50' }} /></p>
          <p>点击或拖拽上传文件</p>
          <p style={{ color: '#999', fontSize: 12 }}>支持任意类型文件，较大文件会自动分片上传</p>
        </Upload.Dragger>
        {uploading && (
          <Progress percent={uploadProgress} status="active" style={{ marginTop: 12 }} />
        )}
      </UploadCard>

      <Table
        columns={columns}
        dataSource={files}
        rowKey="md5"
        pagination={{ pageSize: 10 }}
        locale={{ emptyText: '鏆傛棤鏂囦欢锛岃涓婁紶' }}
      />
    </div>
  );
};

export default FileList;



