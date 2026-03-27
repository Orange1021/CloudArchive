#ifndef _FDFS_API_H
#define _FDFS_API_H

int fdfs_upload_file(const char *filename, const char *confpath, char *fileid);
int fdfs_upload_file1(const char *filename, const char *confpath, char *fileid, int size);
int fdfs_upload_file_to_group(const char *filename, const char *confpath, const char *group, char *fileid);
int fdfs_upload_file_lb(const char *filename, const char *confpath, char *fileid);
int fdfs_download_file(const char *fileid, const char *confpath, const char *localfile);
int fdfs_delete_file(const char *fileid, const char *confpath);

#endif
