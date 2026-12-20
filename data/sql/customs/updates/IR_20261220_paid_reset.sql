-- Immutable purchase receipts. Legacy catalog and daily counters are preserved.
CREATE TABLE IF NOT EXISTS `customs`.`instance_reset_purchases` (
  `operation_id` CHAR(32) CHARACTER SET `ascii` COLLATE `ascii_bin` NOT NULL,
  `guid` INT UNSIGNED NOT NULL,
  `account_id` INT UNSIGNED NOT NULL,
  `map_id` SMALLINT UNSIGNED NOT NULL,
  `instance_id` INT UNSIGNED NOT NULL,
  `difficulty` TINYINT UNSIGNED NOT NULL,
  `lock_size` TINYINT UNSIGNED NOT NULL,
  `shared_mode` TINYINT UNSIGNED NOT NULL,
  `purchased_at` BIGINT UNSIGNED NOT NULL,
  `price_copper` INT UNSIGNED NOT NULL,
  `money_before` INT UNSIGNED NOT NULL,
  `money_after` INT UNSIGNED NOT NULL,
  PRIMARY KEY (`operation_id`),
  KEY `weekly_usage` (`guid`,`purchased_at`,`map_id`,`lock_size`,`difficulty`,`shared_mode`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
