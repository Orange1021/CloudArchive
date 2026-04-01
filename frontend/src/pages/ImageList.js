import React, { useState, useEffect, useCallback } from 'react';
import { Upload, Card, Row, Col, Modal, message, Tooltip, Progress } from 'antd';
import { PlusOutlined, ShareAltOutlined, DeleteOutlined, DownloadOutlined, CheckCircleOutlined, LinkOutlined, FileImageOutlined } from '@ant-design/icons';
import styled from '@emotion/styled';
import { useAuth } from '../contexts/AuthContext';
import { fetchUserImages, uploadImage, deleteImage, shareFile, cancelShareFile, downloadFile } from '../services/images';
import { buildShareLink } from '../services/share';
import { describeFile } from '../services/ai';

const UploadCard = styled(Card)`
  width: 100%;
  height: 100%;
  .ant-upload-select {
    width: 100%;
    height: 200px;
  }
`;

const ImageCard = styled(Card)`
  margin-bottom: 16px;
  .ant-card-cover {
    height: 200px;
    overflow: hidden;
    display: flex;
    align-items: center;
    justify-content: center;

    img {
      max-width: 100%;
      max-height: 100%;
      object-fit: contain;
      cursor: pointer;
    }

    .file-placeholder {
      color: #7a7a7a;
      text-align: center;
      font-size: 12px;
      line-height: 1.6;
    }
  }
`;

const IMAGE_TYPES = ['png', 'jpg', 'jpeg', 'gif', 'bmp', 'webp', 'svg'];

const ImageList = () => {
  const [images, setImages] = useState([]);
  const [previewVisible, setPreviewVisible] = useState(false);
  const [previewImage, setPreviewImage] = useState('');
  const [previewTitle, setPreviewTitle] = useState('');
  const [uploading, setUploading] = useState(false);
  const [uploadProgress, setUploadProgress] = useState(0);
  const { user, logout } = useAuth();
  const uploadingRef = React.useRef(false);

  const isImageFile = useCallback((file) => {
    const type = (file.type || '').toLowerCase();
    return IMAGE_TYPES.includes(type);
  }, []);

  const fetchImages = useCallback(async () => {
    try {
      const filesWithUrls = await fetchUserImages(user);
      setImages(filesWithUrls.filter(isImageFile));
    } catch (error) {
      console.error('获取图片列表错误:', error);
      if (error.tokenExpired) {
        message.error('登录已过期，请重新登录');
        logout();
        return;
      }
      message.error('获取图片列表失败，请检查网络连接');
    }
  }, [user, logout, isImageFile]);

  useEffect(() => {
    if (user && user.token) {
      fetchImages();
    }
  }, [user, fetchImages]);

  const handleUpload = async (file) => {
    if (uploadingRef.current) return;
    uploadingRef.current = true;

    try {
      setUploading(true);
      setUploadProgress(0);
      await uploadImage(file, user, (progress) => setUploadProgress(progress));
      message.success('上传成功');
      describeFile(file, user).catch(() => {});
      fetchImages();
    } catch (error) {
      console.error('上传错误:', error);
      message.error('上传失败');
    } finally {
      uploadingRef.current = false;
      setUploading(false);
      setUploadProgress(0);
    }
  };

  const handleDelete = async (image) => {
    try {
      await deleteImage(image, user);
      message.success('删除成功');
      fetchImages();
    } catch (error) {
      console.error('删除错误:', error);
      message.error('删除失败');
    }
  };

  const handlePreview = (file) => {
    if (!file.url) {
      message.info('Private image preview is disabled. Use download instead.');
      return;
    }
    setPreviewImage(file.url);
    setPreviewTitle(file.name || file.file_name || '预览');
    setPreviewVisible(true);
  };

  const handleShare = async (image) => {
    try {
      await shareFile(image, user);
      message.success('分享成功');
      fetchImages();
    } catch (error) {
      console.error('分享错误:', error);
      message.error('分享失败');
    }
  };

  const handleCancelShare = async (image) => {
    try {
      await cancelShareFile(image, user);
      message.success('取消分享成功');
      fetchImages();
    } catch (error) {
      console.error('取消分享错误:', error);
      message.error('取消分享失败');
    }
  };

  const handleLinkShare = async (image) => {
    const inputCode = window.prompt('可选：输入提取码（留空自动生成）', '');
    if (inputCode === null) return;

    try {
      const customCode = (inputCode || '').trim();
      const data = await shareFile(image, user, { scope: 'link', code: customCode });
      const shareCode = data.share_code || customCode || '';
      const link = buildShareLink(data.share_id, shareCode);

      try {
        await navigator.clipboard.writeText(link);
      } catch (_) {}

      Modal.info({
        title: '私链分享已创建',
        content: `链接：${link}${shareCode ? ` 提取码：${shareCode}` : ''}`
      });
    } catch (error) {
      console.error('私链分享错误:', error);
      message.error('私链分享失败');
    }
  };

  const handleDownload = async (image) => {
    try {
      await downloadFile(image, user);
    } catch (e) {
      message.error(`下载失败：${e.message || ''}`);
    }
  };

  return (
    <div>
      <Row gutter={[16, 16]}>
        <Col xs={24} sm={12} md={8} lg={6}>
          <UploadCard>
            <Upload.Dragger
              accept="image/*"
              showUploadList={false}
              disabled={uploading}
              beforeUpload={(file) => {
                handleUpload(file);
                return false;
              }}
            >
              <p><PlusOutlined /></p>
              <p>点击或拖拽上传图片</p>
            </Upload.Dragger>
            {uploading && <Progress percent={uploadProgress} status="active" style={{ marginTop: 12 }} />}
          </UploadCard>
        </Col>

        {images.map((image) => (
          <Col xs={24} sm={12} md={8} lg={6} key={image.id || `${image.md5}-${image.file_name || image.name}`}>
            <ImageCard
              cover={
                image.url ? (
                  <img alt={image.name || image.file_name} src={image.url} onClick={() => handlePreview(image)} />
                ) : (
                  <div className="file-placeholder">
                    <FileImageOutlined style={{ fontSize: 24 }} />
                    <div>Private image</div>
                  </div>
                )
              }
              actions={[
                image.share_status === 1 ? (
                  <Tooltip title="点击取消分享" key="cancel-share">
                    <CheckCircleOutlined style={{ color: '#52c41a' }} onClick={() => handleCancelShare(image)} />
                  </Tooltip>
                ) : (
                  <Tooltip title="公开分享" key="public-share">
                    <ShareAltOutlined onClick={() => handleShare(image)} />
                  </Tooltip>
                ),
                <Tooltip title="下载" key="download">
                  <DownloadOutlined onClick={() => handleDownload(image)} />
                </Tooltip>,
                <Tooltip title="私链分享" key="link-share">
                  <LinkOutlined onClick={() => handleLinkShare(image)} />
                </Tooltip>,
                <Tooltip title="删除" key="delete">
                  <DeleteOutlined onClick={() => handleDelete(image)} />
                </Tooltip>
              ]}
            >
              <Card.Meta
                title={image.name || image.file_name}
                description={`下载次数：${image.pv || 0}`}
              />
            </ImageCard>
          </Col>
        ))}
      </Row>

      <Modal
        open={previewVisible}
        title={previewTitle}
        footer={null}
        onCancel={() => setPreviewVisible(false)}
      >
        <img alt={previewTitle} style={{ width: '100%' }} src={previewImage} />
      </Modal>
    </div>
  );
};

export default ImageList;
