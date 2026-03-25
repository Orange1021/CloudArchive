#include <errno.h>

#include "fdfs_client.h"
#include "make_log.h"

#define FDFS_LOG_MODULE "fdfs"
#define FDFS_LOG_PROC   "api"

int fdfs_upload_file(const char *filename, const char *confpath, char *fileid)
{
    char group_name[FDFS_GROUP_NAME_MAX_LEN + 1] = {0};
    ConnectionInfo *tracker = NULL;
    ConnectionInfo storage;
    int result = 0;
    int store_path_index = 0;

    if (filename == NULL || confpath == NULL || fileid == NULL)
    {
        return EINVAL;
    }

    log_init();
    g_log_context.log_level = LOG_ERR;
    ignore_signal_pipe();

    result = fdfs_client_init(confpath);
    if (result != 0)
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "fdfs_client_init fail, error no: %d, error info: %s",
            result, STRERROR(result));
        return result;
    }

    tracker = tracker_get_connection();
    if (tracker == NULL)
    {
        result = (errno != 0) ? errno : ECONNREFUSED;
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC, "tracker_get_connection fail");
        fdfs_client_destroy();
        return result;
    }

    result = tracker_query_storage_store(tracker, &storage, group_name, &store_path_index);
    if (result != 0)
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "tracker_query_storage_store fail, error no: %d, error info: %s",
            result, STRERROR(result));
        tracker_close_connection_ex(tracker, true);
        fdfs_client_destroy();
        return result;
    }

    result = storage_upload_by_filename1(tracker, &storage, store_path_index,
                                         filename, NULL, NULL, 0, group_name, fileid);
    if (result == 0)
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC, "upload file success, fileID = %s", fileid);
    }
    else
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "upload file fail, error no: %d, error info: %s",
            result, STRERROR(result));
    }

    tracker_close_connection_ex(tracker, true);
    fdfs_client_destroy();
    return result;
}

int fdfs_upload_file1(const char *filename, const char *confpath, char *fileid, int size)
{
    (void)size;
    return fdfs_upload_file(filename, confpath, fileid);
}

int fdfs_download_file(const char *fileid, const char *confpath, const char *localfile)
{
    ConnectionInfo *tracker = NULL;
    ConnectionInfo storage;
    int result = 0;
    int64_t file_size = 0;

    if (fileid == NULL || confpath == NULL || localfile == NULL)
    {
        return EINVAL;
    }

    log_init();
    g_log_context.log_level = LOG_ERR;
    ignore_signal_pipe();

    result = fdfs_client_init(confpath);
    if (result != 0)
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "fdfs_client_init fail, error no: %d, error info: %s",
            result, STRERROR(result));
        return result;
    }

    tracker = tracker_get_connection();
    if (tracker == NULL)
    {
        result = (errno != 0) ? errno : ECONNREFUSED;
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC, "tracker_get_connection fail");
        fdfs_client_destroy();
        return result;
    }

    result = tracker_query_storage_fetch1(tracker, &storage, fileid);
    if (result != 0)
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "tracker_query_storage_fetch1 fail, error no: %d, error info: %s",
            result, STRERROR(result));
        tracker_close_connection_ex(tracker, true);
        fdfs_client_destroy();
        return result;
    }

    result = storage_download_file_to_file1(tracker, &storage, fileid, localfile, &file_size);
    if (result == 0)
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "download file success, fileID = %s, size = %ld",
            fileid, (long)file_size);
    }
    else
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "download file fail, error no: %d, error info: %s",
            result, STRERROR(result));
    }

    tracker_close_connection_ex(tracker, true);
    fdfs_client_destroy();
    return result;
}

int fdfs_delete_file(const char *fileid, const char *confpath)
{
    ConnectionInfo *tracker = NULL;
    ConnectionInfo storage;
    int result = 0;

    if (fileid == NULL || confpath == NULL)
    {
        return EINVAL;
    }

    log_init();
    g_log_context.log_level = LOG_ERR;
    ignore_signal_pipe();

    result = fdfs_client_init(confpath);
    if (result != 0)
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "fdfs_client_init fail, error no: %d, error info: %s",
            result, STRERROR(result));
        return result;
    }

    tracker = tracker_get_connection();
    if (tracker == NULL)
    {
        result = (errno != 0) ? errno : ECONNREFUSED;
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC, "tracker_get_connection fail");
        fdfs_client_destroy();
        return result;
    }

    result = tracker_query_storage_update1(tracker, &storage, fileid);
    if (result != 0)
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "tracker_query_storage_update1 fail, error no: %d, error info: %s",
            result, STRERROR(result));
        tracker_close_connection_ex(tracker, true);
        fdfs_client_destroy();
        return result;
    }

    result = storage_delete_file1(tracker, &storage, fileid);
    if (result == 0)
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC, "delete file success, fileID = %s", fileid);
    }
    else
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "delete file fail, error no: %d, error info: %s",
            result, STRERROR(result));
    }

    tracker_close_connection_ex(tracker, true);
    fdfs_client_destroy();
    return result;
}
