-- Initialize database and users.
CREATE DATABASE IF NOT EXISTS `cloudarchive` DEFAULT CHARACTER SET utf8 COLLATE utf8_general_ci;

CREATE USER IF NOT EXISTS 'cloudarchive'@'%' IDENTIFIED BY '123456';
GRANT ALL PRIVILEGES ON cloudarchive.* TO 'cloudarchive'@'%';
GRANT ALL PRIVILEGES ON cloudarchive.* TO 'root'@'%';
FLUSH PRIVILEGES;

USE `cloudarchive`;

DROP TABLE IF EXISTS `file_info`;
CREATE TABLE `file_info` (
  `id` bigint(20) NOT NULL AUTO_INCREMENT COMMENT 'primary key',
  `md5` varchar(256) NOT NULL COMMENT 'file md5',
  `file_id` varchar(256) NOT NULL COMMENT 'fastdfs file id',
  `url` varchar(512) NOT NULL COMMENT 'file access url',
  `size` bigint(20) DEFAULT '0' COMMENT 'file size in bytes',
  `type` varchar(32) DEFAULT '' COMMENT 'file extension/type',
  `count` int(11) DEFAULT '0' COMMENT 'reference count',
  PRIMARY KEY (`id`),
  UNIQUE KEY `uq_md5` (`md5`(191))
) ENGINE=InnoDB DEFAULT CHARSET=utf8 COMMENT='file metadata';

DROP TABLE IF EXISTS `user_file_count`;
CREATE TABLE `user_file_count` (
  `id` int(11) NOT NULL AUTO_INCREMENT,
  `user` varchar(128) NOT NULL COMMENT 'username',
  `count` int(11) DEFAULT NULL COMMENT 'file count',
  PRIMARY KEY (`id`),
  UNIQUE KEY `user_UNIQUE` (`user`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8 COMMENT='user file count';

DROP TABLE IF EXISTS `user_file_list`;
CREATE TABLE `user_file_list` (
  `id` int(11) NOT NULL AUTO_INCREMENT COMMENT 'primary key',
  `user` varchar(32) NOT NULL COMMENT 'username',
  `md5` varchar(256) NOT NULL COMMENT 'file md5',
  `create_time` timestamp NULL DEFAULT CURRENT_TIMESTAMP COMMENT 'upload time',
  `file_name` varchar(128) DEFAULT NULL COMMENT 'file name',
  `shared_status` int(11) DEFAULT NULL COMMENT 'share status 0/1',
  `pv` int(11) DEFAULT NULL COMMENT 'download/page-view count',
  PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8 COMMENT='user file list';

DROP TABLE IF EXISTS `user_info`;
CREATE TABLE `user_info` (
  `id` bigint(20) NOT NULL AUTO_INCREMENT COMMENT 'primary key',
  `user_name` varchar(32) NOT NULL DEFAULT '' COMMENT 'username',
  `nick_name` varchar(32) CHARACTER SET utf8mb4 NOT NULL DEFAULT '' COMMENT 'nickname',
  `password` varchar(32) NOT NULL DEFAULT '' COMMENT 'password hash',
  `salt` varchar(32) NOT NULL DEFAULT '' COMMENT 'password salt',
  `phone` varchar(16) NOT NULL DEFAULT '' COMMENT 'phone number',
  `email` varchar(64) DEFAULT '' COMMENT 'email',
  `api_key` varchar(256) DEFAULT '' COMMENT 'DashScope API Key',
  `create_time` timestamp NULL DEFAULT CURRENT_TIMESTAMP COMMENT 'create time',
  PRIMARY KEY (`id`),
  UNIQUE KEY `uq_nick_name` (`nick_name`),
  UNIQUE KEY `uq_user_name` (`user_name`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8 COMMENT='user table';

-- AI description and embedding table.
CREATE TABLE IF NOT EXISTS `file_ai_desc` (
  `id` bigint NOT NULL AUTO_INCREMENT,
  `md5` varchar(256) NOT NULL COMMENT 'references file_info.md5',
  `description` text NOT NULL COMMENT 'ai-generated description',
  `embedding` mediumblob DEFAULT NULL COMMENT 'embedding float vector bytes',
  `faiss_id` int DEFAULT -1 COMMENT 'faiss vector id',
  `model` varchar(64) DEFAULT '' COMMENT 'model name',
  `status` tinyint DEFAULT 0 COMMENT '0=pending 1=ready 2=failed',
  `create_time` timestamp NULL DEFAULT CURRENT_TIMESTAMP,
  PRIMARY KEY (`id`),
  UNIQUE KEY `uq_md5` (`md5`(191))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='AI file description table';

-- New unified share model (public/link)
DROP TABLE IF EXISTS `share_acl`;
CREATE TABLE `share_acl` (
  `id` bigint NOT NULL AUTO_INCREMENT,
  `share_id` varchar(64) NOT NULL,
  `target_user` varchar(32) NOT NULL,
  `create_time` timestamp NULL DEFAULT CURRENT_TIMESTAMP,
  PRIMARY KEY (`id`),
  UNIQUE KEY `uq_share_target` (`share_id`, `target_user`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='share acl table';

DROP TABLE IF EXISTS `share_record`;
CREATE TABLE `share_record` (
  `id` bigint NOT NULL AUTO_INCREMENT,
  `share_id` varchar(64) NOT NULL,
  `owner` varchar(32) NOT NULL,
  `md5` varchar(256) NOT NULL,
  `file_name` varchar(128) NOT NULL,
  `scope` enum('public','link') NOT NULL DEFAULT 'public',
  `share_code` varchar(16) DEFAULT '',
  `status` tinyint NOT NULL DEFAULT 1,
  `pv` bigint NOT NULL DEFAULT 0,
  `create_time` timestamp NULL DEFAULT CURRENT_TIMESTAMP,
  PRIMARY KEY (`id`),
  UNIQUE KEY `uq_share_id` (`share_id`),
  KEY `idx_scope_status_pv` (`scope`, `status`, `pv`),
  KEY `idx_owner_status` (`owner`, `status`),
  KEY `idx_file_lookup` (`md5`(191), `file_name`, `status`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='unified share table';
