-- Idempotent migration for unified share model.

CREATE TABLE IF NOT EXISTS `share_acl` (
  `id` bigint NOT NULL AUTO_INCREMENT,
  `share_id` varchar(64) NOT NULL,
  `target_user` varchar(32) NOT NULL,
  `create_time` timestamp NULL DEFAULT CURRENT_TIMESTAMP,
  PRIMARY KEY (`id`),
  UNIQUE KEY `uq_share_target` (`share_id`, `target_user`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS `share_record` (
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
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Compatibility patch for legacy schema.
SET @sql := IF(
  EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema = DATABASE() AND table_name = 'share_record' AND column_name = 'scope'),
  'DO 1',
  'ALTER TABLE `share_record` ADD COLUMN `scope` enum(''public'',''link'') NOT NULL DEFAULT ''public'''
);
PREPARE stmt FROM @sql; EXECUTE stmt; DEALLOCATE PREPARE stmt;

SET @sql := IF(
  EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema = DATABASE() AND table_name = 'share_record' AND column_name = 'share_code'),
  'DO 1',
  'ALTER TABLE `share_record` ADD COLUMN `share_code` varchar(16) DEFAULT '''''
);
PREPARE stmt FROM @sql; EXECUTE stmt; DEALLOCATE PREPARE stmt;

SET @sql := IF(
  EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema = DATABASE() AND table_name = 'share_record' AND column_name = 'status'),
  'DO 1',
  'ALTER TABLE `share_record` ADD COLUMN `status` tinyint NOT NULL DEFAULT 1'
);
PREPARE stmt FROM @sql; EXECUTE stmt; DEALLOCATE PREPARE stmt;

SET @sql := IF(
  EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema = DATABASE() AND table_name = 'share_record' AND column_name = 'pv'),
  'DO 1',
  'ALTER TABLE `share_record` ADD COLUMN `pv` bigint NOT NULL DEFAULT 0'
);
PREPARE stmt FROM @sql; EXECUTE stmt; DEALLOCATE PREPARE stmt;

SET @sql := IF(
  EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema = DATABASE() AND table_name = 'share_record' AND column_name = 'create_time'),
  'DO 1',
  'ALTER TABLE `share_record` ADD COLUMN `create_time` timestamp NULL DEFAULT CURRENT_TIMESTAMP'
);
PREPARE stmt FROM @sql; EXECUTE stmt; DEALLOCATE PREPARE stmt;

SET @sql := IF(
  EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema = DATABASE() AND table_name = 'user_info' AND column_name = 'api_key'),
  'DO 1',
  'ALTER TABLE `user_info` ADD COLUMN `api_key` varchar(256) DEFAULT '''''
);
PREPARE stmt FROM @sql; EXECUTE stmt; DEALLOCATE PREPARE stmt;

