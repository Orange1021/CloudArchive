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
      // 过滤图片文件，只显示非图片文件。
      const imageExts = ['png', 'jpg', 'jpeg', 'gif', 'bmp', 'webp', 'svg', 'ico'];
      const nonImageFiles = data.filter(f => {
        const ext = (f.type || '').toLowerCase();
        return !imageExts.includes(ext);
      });
      setFiles(nonImageFiles);
    } catch (error) {
      console.error('获取文件列表错误:', error);
      if (error.tokenExpired) {
        message.error('登录已过期，请重新登录');
        logout();
        return;
      }
      message.error('获取文件列表失败，请检查网络连接');
    }
  }, [user, logout]);

  const handleUpload = async (file) => {
    // 用 ref 同步判断，避免异步状态更新导致重复触发。
    if (uploadingRef.current) return;
    uploadingRef.current = true;

    try {
      setUploading(true);
      setUploadProgress(0);
      await uploadImage(file, user, (progress) => {
        setUploadProgress(progress);
      });
      message.success('上传成功');
      fetchFiles();
    } catch (error) {
      console.error('上传错误:', error);
      message.error('上传失败');
    } finally {
      uploadingRef.current = false;
      setUploading(false);
      setUploadProgress(0);
    }
  };

  const handleDelete = async (record) => {
    try {
      await deleteImage(record, user);
      message.success('删除成功');
      fetchFiles();
    } catch (error) {
      console.error('删除错误:', error);
      message.error('删除失败');
    }
  };

  const handleShare = async (record) => {
    try {
      await shareFile(record, user);
      message.success('分享成功');
      fetchFiles();
    } catch (error) {
      console.error('分享错误:', error);
      message.error('分享失败');
    }
  };

  const handleCancelShare = async (record) => {
    try {
      await cancelShareFile(record, user);
      message.success('取消分享成功');
      fetchFiles();
    } catch (error) {
      console.error('取消分享错误:', error);
      message.error('取消分享失败');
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
      try {
        await navigator.clipboard.writeText(link);
      } catch (_) {}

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
      message.error('下载失败：' + e.message);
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
      title: '类型',
      dataIndex: 'type',
      key: 'type',
      width: 80,
      render: (t) => (t || '').toUpperCase(),
    },
    {
      title: '大小',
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
      title: '上传时间',
      dataIndex: 'create_time',
      key: 'create_time',
      width: 180,
    },
    {
      title: '下载次数',
      dataIndex: 'pv',
      key: 'pv',
      width: 90,
    },
    {
      title: '操作',
      key: 'action',
      width: 200,
      render: (_, record) => (
        <Space>
          {record.share_status === 1 ? (
            <Tooltip title="点击取消分享">
              <Button type="text" icon={<CheckCircleOutlined style={{ color: '#52c41a' }} />} onClick={() => handleCancelShare(record)} />
            </Tooltip>
          ) : (
            <Tooltip title="分享">
              <Button type="text" icon={<ShareAltOutlined />} onClick={() => handleShare(record)} />
            </Tooltip>
          )}
          <Tooltip title="下载">
            <Button type="text" icon={<DownloadOutlined />} onClick={() => handleDownload(record)} />
          </Tooltip>
          <Tooltip title="私链分享">
            <Button type="text" icon={<LinkOutlined />} onClick={() => handleLinkShare(record)} />
          </Tooltip>
          <Tooltip title="删除">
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
        locale={{ emptyText: '暂无文件，请上传' }}
      />
    </div>
  );
};

export default FileList;
