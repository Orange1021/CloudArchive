-- Convert file_info.url from absolute URLs to relative paths.
-- Examples:
--   http://172.30.0.3:80/group1/M00/... -> /group1/M00/...
--   https://example.com/group2/M00/...  -> /group2/M00/...
--   group3/M00/...                      -> /group3/M00/...

UPDATE file_info
SET url = CONCAT('/group', SUBSTRING(url, LOCATE('/group', url) + 6))
WHERE url LIKE 'http://%/group%/%'
   OR url LIKE 'https://%/group%/%';

UPDATE file_info
SET url = CONCAT('/group', SUBSTRING(url, LOCATE('group', url) + 5))
WHERE url REGEXP '^group[0-9]+/.*';

