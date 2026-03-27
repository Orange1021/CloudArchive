#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fdfs_api.h"
#include "fdfs_client.h"
#include "make_log.h"

#define FDFS_LOG_MODULE "fdfs"
#define FDFS_LOG_PROC   "api"
#define FDFS_LB_MAX_GROUPS 64

static unsigned int g_lb_rr_seq = 0;

static int fdfs_client_prepare(const char *confpath)
{
    int result = 0;

    log_init();
    g_log_context.log_level = LOG_ERR;
    ignore_signal_pipe();

    result = fdfs_client_init(confpath);
    if (result != 0)
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "fdfs_client_init fail, error no: %d, error info: %s",
            result, STRERROR(result));
    }
    return result;
}

static int fdfs_upload_with_tracker(ConnectionInfo *tracker, const char *filename,
                                    const char *preferred_group, char *fileid)
{
    char group_name[FDFS_GROUP_NAME_MAX_LEN + 1] = {0};
    ConnectionInfo storage;
    int result = 0;
    int store_path_index = 0;

    if (preferred_group != NULL && preferred_group[0] != '\0')
    {
        snprintf(group_name, sizeof(group_name), "%s", preferred_group);
        result = tracker_query_storage_store_with_group(tracker, group_name, &storage, &store_path_index);
        if (result != 0)
        {
            LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
                "tracker_query_storage_store_with_group(%s) fail, error no: %d, error info: %s",
                group_name, result, STRERROR(result));
            return result;
        }
    }
    else
    {
        result = tracker_query_storage_store(tracker, &storage, group_name, &store_path_index);
        if (result != 0)
        {
            LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
                "tracker_query_storage_store fail, error no: %d, error info: %s",
                result, STRERROR(result));
            return result;
        }
    }

    result = storage_upload_by_filename1(tracker, &storage, store_path_index,
                                         filename, NULL, NULL, 0, group_name, fileid);
    if (result == 0)
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "upload file success, group=%s, fileID=%s",
            group_name, fileid);
    }
    else
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "upload file fail, group=%s, error no: %d, error info: %s",
            group_name, result, STRERROR(result));
    }

    return result;
}

static int cmp_group_free_mb_desc(const void *a, const void *b)
{
    const FDFSGroupStat *ga = (const FDFSGroupStat *)a;
    const FDFSGroupStat *gb = (const FDFSGroupStat *)b;

    if (ga->free_mb > gb->free_mb) return -1;
    if (ga->free_mb < gb->free_mb) return 1;
    return strcmp(ga->group_name, gb->group_name);
}

int fdfs_upload_file(const char *filename, const char *confpath, char *fileid)
{
    return fdfs_upload_file_to_group(filename, confpath, NULL, fileid);
}

int fdfs_upload_file_to_group(const char *filename, const char *confpath,
                              const char *group, char *fileid)
{
    ConnectionInfo *tracker = NULL;
    int result = 0;

    if (filename == NULL || confpath == NULL || fileid == NULL)
    {
        return EINVAL;
    }

    result = fdfs_client_prepare(confpath);
    if (result != 0)
    {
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

    result = fdfs_upload_with_tracker(tracker, filename, group, fileid);

    tracker_close_connection_ex(tracker, true);
    fdfs_client_destroy();
    return result;
}

int fdfs_upload_file_lb(const char *filename, const char *confpath, char *fileid)
{
    FDFSGroupStat group_stats[FDFS_LB_MAX_GROUPS];
    FDFSGroupStat active_stats[FDFS_LB_MAX_GROUPS];
    int active_count = 0;
    int top_count = 0;
    int group_count = 0;
    int last_error = 0;
    int result = 0;
    ConnectionInfo *tracker = NULL;

    if (filename == NULL || confpath == NULL || fileid == NULL)
    {
        return EINVAL;
    }

    result = fdfs_client_prepare(confpath);
    if (result != 0)
    {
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

    result = tracker_list_groups(tracker, group_stats, FDFS_LB_MAX_GROUPS, &group_count);
    tracker_close_connection_ex(tracker, true);
    tracker = NULL;

    if (result == 0 && group_count > 0)
    {
        int i = 0;
        int start_idx = 0;

        qsort(group_stats, (size_t)group_count, sizeof(group_stats[0]), cmp_group_free_mb_desc);

        for (i = 0; i < group_count; ++i)
        {
            if (group_stats[i].active_count <= 0)
            {
                continue;
            }
            active_stats[active_count++] = group_stats[i];
        }

        if (active_count > 0)
        {
            int max_free_mb = active_stats[0].free_mb;

            for (i = 0; i < active_count; ++i)
            {
                if (active_stats[i].free_mb == max_free_mb)
                {
                    top_count++;
                }
                else
                {
                    break;
                }
            }

            if (top_count <= 0)
            {
                top_count = active_count;
            }
            start_idx = (int)(g_lb_rr_seq++ % (unsigned int)top_count);

            for (i = 0; i < active_count; ++i)
            {
                int idx = 0;
                if (i < top_count)
                {
                    idx = (start_idx + i) % top_count;
                }
                else
                {
                    idx = i;
                }

                tracker = tracker_get_connection();
                if (tracker == NULL)
                {
                    last_error = (errno != 0) ? errno : ECONNREFUSED;
                    LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC, "tracker_get_connection fail");
                    break;
                }

                result = fdfs_upload_with_tracker(tracker, filename, active_stats[idx].group_name, fileid);
                tracker_close_connection_ex(tracker, true);
                tracker = NULL;
                if (result == 0)
                {
                    fdfs_client_destroy();
                    return 0;
                }
                last_error = result;
            }
        }
    }
    else
    {
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC,
            "tracker_list_groups fail or empty groups, fallback to default upload, error=%d",
            result);
        last_error = result;
    }

    tracker = tracker_get_connection();
    if (tracker == NULL)
    {
        result = (errno != 0) ? errno : ECONNREFUSED;
        LOG(FDFS_LOG_MODULE, FDFS_LOG_PROC, "tracker_get_connection fail");
        fdfs_client_destroy();
        return result;
    }

    result = fdfs_upload_with_tracker(tracker, filename, NULL, fileid);
    tracker_close_connection_ex(tracker, true);
    fdfs_client_destroy();

    if (result != 0 && last_error != 0)
    {
        return last_error;
    }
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
