-- 閸掓稑缂撻弫鐗堝祦鎼?CREATE DATABASE IF NOT EXISTS `yuncunchu` DEFAULT CHARACTER SET utf8 COLLATE utf8_general_ci;

-- 閹哄牊娼?(MySQL 8.0 闂団偓鐟曚礁鍘?CREATE USER 閸?GRANT)
CREATE USER IF NOT EXISTS 'yuncunchu'@'%' IDENTIFIED BY '123456';
GRANT ALL PRIVILEGES ON yuncunchu.* TO 'yuncunchu'@'%';
GRANT ALL PRIVILEGES ON yuncunchu.* TO 'root'@'%';
FLUSH PRIVILEGES;

USE `yuncunchu`;

DROP TABLE IF EXISTS `file_info`;
CREATE TABLE `file_info` (
  `id` bigint(20) NOT NULL AUTO_INCREMENT COMMENT '閺傚洣娆㈡惔蹇撳娇閿涘矁鍤滈崝銊┾偓鎺戭杻閿涘奔瀵岄柨?,
  `md5` varchar(256) NOT NULL COMMENT '閺傚洣娆d5',
  `file_id` varchar(256) NOT NULL COMMENT '閺傚洣娆d:/group1/M00/00/00/xxx.png',
  `url` varchar(512) NOT NULL COMMENT '閺傚洣娆rl 192.168.52.139:80/group1/M00/00/00/xxx.png',
  `size` bigint(20) DEFAULT '0' COMMENT '閺傚洣娆㈡径褍鐨? 娴犮儱鐡ч懞鍌欒礋閸楁洑缍?,
  `type` varchar(32) DEFAULT '' COMMENT '閺傚洣娆㈢猾璇茬€烽敍?png, zip, mp4閳ワ腹鈧?,
  `count` int(11) DEFAULT '0' COMMENT '閺傚洣娆㈠鏇犳暏鐠佲剝鏆?姒涙顓绘稉?閵嗗倹鐦℃晶鐐插娑撯偓娑擃亞鏁ら幋閿嬪閺堝顒濋弬鍥︽閿涘本顒濈拋鈩冩殶閸?1',
  PRIMARY KEY (`id`),
  UNIQUE KEY `uq_md5` (`md5`(191))
) ENGINE=InnoDB DEFAULT CHARSET=utf8 COMMENT='閺傚洣娆㈡穱鈩冧紖鐞?;

DROP TABLE IF EXISTS `user_file_count`;
CREATE TABLE `user_file_count` (
  `id` int(11) NOT NULL AUTO_INCREMENT,
  `user` varchar(128) NOT NULL COMMENT '閺傚洣娆㈤幍鈧仦鐐垫暏閹?,
  `count` int(11) DEFAULT NULL COMMENT '閹枫儲婀侀弬鍥︽閻ㄥ嫭鏆熼柌?,
  PRIMARY KEY (`id`),
  UNIQUE KEY `user_UNIQUE` (`user`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8 COMMENT='閻劍鍩涢弬鍥︽閺佷即鍣虹悰?;

DROP TABLE IF EXISTS `user_file_list`;
CREATE TABLE `user_file_list` (
  `id` int(11) NOT NULL AUTO_INCREMENT COMMENT '缂傛牕褰?,
  `user` varchar(32) NOT NULL COMMENT '閺傚洣娆㈤幍鈧仦鐐垫暏閹?,
  `md5` varchar(256) NOT NULL COMMENT '閺傚洣娆d5',
  `create_time` timestamp NULL DEFAULT CURRENT_TIMESTAMP COMMENT '閺傚洣娆㈤崚娑樼紦閺冨爼妫?,
  `file_name` varchar(128) DEFAULT NULL COMMENT '閺傚洣娆㈤崥宥呯摟',
  `shared_status` int(11) DEFAULT NULL COMMENT '閸忓彉闊╅悩鑸碘偓? 0娑撶儤鐥呴張澶婂彙娴滎偓绱?1娑撳搫鍙℃禍?,
  `pv` int(11) DEFAULT NULL COMMENT '閺傚洣娆㈡稉瀣祰闁插骏绱濇妯款吇閸婇棿璐?閿涘奔绗呮潪鎴掔濞嗏€冲1',
  PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8 COMMENT='閻劍鍩涢弬鍥︽閸掓銆?;

DROP TABLE IF EXISTS `user_info`;
CREATE TABLE `user_info` (
  `id` bigint(20) NOT NULL AUTO_INCREMENT COMMENT '閻劍鍩涙惔蹇撳娇閿涘矁鍤滈崝銊┾偓鎺戭杻閿涘奔瀵岄柨?,
  `user_name` varchar(32) NOT NULL DEFAULT '' COMMENT '閻劍鍩涢崥宥囆?,
  `nick_name` varchar(32) CHARACTER SET utf8mb4 NOT NULL DEFAULT '' COMMENT '閻劍鍩涢弰鐢敌?,
  `password` varchar(32) NOT NULL DEFAULT '' COMMENT '鐎靛棛鐖?,
  `salt` varchar(32) NOT NULL DEFAULT '' COMMENT '鐎靛棛鐖滈惄鎰偓?,
  `phone` varchar(16) NOT NULL DEFAULT '' COMMENT '閹靛婧€閸欓鐖?,
  `email` varchar(64) DEFAULT '' COMMENT '闁喚顔?,
  `api_key` varchar(256) DEFAULT '' COMMENT '閻劍鍩涢惃?DashScope API Key',
  `create_time` timestamp NULL DEFAULT CURRENT_TIMESTAMP COMMENT '閺冨爼妫?,
  PRIMARY KEY (`id`),
  UNIQUE KEY `uq_nick_name` (`nick_name`),
  UNIQUE KEY `uq_user_name` (`user_name`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8 COMMENT='閻劍鍩涙穱鈩冧紖鐞?;

-- AI 閺傚洣娆㈤幓蹇氬牚鐞涱煉绱欓悽銊ょ艾閸氭垿鍣哄Λ鈧槐顫礆
CREATE TABLE IF NOT EXISTS `file_ai_desc` (
  `id` bigint NOT NULL AUTO_INCREMENT,
  `md5` varchar(256) NOT NULL COMMENT '鐎电懓绨?file_info.md5',
  `description` text NOT NULL COMMENT 'AI 閻㈢喐鍨氶惃鍕瀮娴犺泛鍞寸€硅寮挎潻?,
  `embedding` mediumblob DEFAULT NULL COMMENT '閸氭垿鍣烘惔蹇撳灙閸?float[1024]閿涘矂鍣稿铏瑰偍瀵洜鏁?,
  `faiss_id` int DEFAULT -1 COMMENT 'FAISS 缁便垹绱╂稉顓犳畱 ID',
  `model` varchar(64) DEFAULT '' COMMENT '娴ｈ法鏁ら惃鍕侀崹瀣倳',
  `status` tinyint DEFAULT 0 COMMENT '0=瀵板懎顦╅悶?1=鐎瑰本鍨?2=婢惰精瑙?,
  `create_time` timestamp NULL DEFAULT CURRENT_TIMESTAMP,
  PRIMARY KEY (`id`),
  UNIQUE KEY `uq_md5` (`md5`(191))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='AI閺傚洣娆㈤幓蹇氬牚娑撳骸鎮滈柌蹇氥€?;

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

