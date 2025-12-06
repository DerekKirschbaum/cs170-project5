#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include "disk.h"

#define ID 0x123456
#define BLOCK_SIZE 4096

typedef struct {
    int id;
    int total_blocks;
    int fat_start;
    int fat_length;
    int dir_start;
    int dir_length;
    int data_start;
    int data_blocks;
} superblock;

typedef struct {
    char name[16];
    int head;
    int file_size;
    char used;
} directoryentry;

typedef struct {
    int dir_in;
    int offset;
    char used;
} fdentry;

fdentry fd_table[32];
superblock sb;
directoryentry root_dir[64];
int mounted = 0;
int* fat = NULL;

int make_fs(char *disk_name) {
    if(make_disk(disk_name) < 0) return -1;
    if(open_disk(disk_name) < 0) return -1;

    sb.id = ID;
    sb.total_blocks = 8192;
    sb.fat_start = 1;
    sb.fat_length = 4;
    sb.dir_start = 5;
    sb.dir_length = 1;
    sb.data_start = 6;
    sb.data_blocks = 4096;

    memset(root_dir, 0, sizeof(root_dir));
    for(int i = 0; i < 64; i++) {
        root_dir[i].used = 0;
        root_dir[i].head = -1;
        root_dir[i].file_size = 0;
        root_dir[i].name[0] = '\0';
    }

    int* tmp_fat = calloc(sb.data_blocks, sizeof(int));

    char block[BLOCK_SIZE];
    memset(block, 0, BLOCK_SIZE);
    memcpy(block, &sb, sizeof(superblock));

    if(block_write(0, block) < 0) {
        free(tmp_fat);
        close_disk();
        return -1;
    }

    for (int i = 0; i < sb.fat_length; i++) {
        memcpy(block, (((char*)tmp_fat) + (i * BLOCK_SIZE)), BLOCK_SIZE);
        if (block_write(sb.fat_start + i, block) < 0) {
            free(tmp_fat);
            close_disk();
            return -1;
        }
    }

    memset(block, 0, BLOCK_SIZE);
    memcpy(block, root_dir, sizeof(root_dir));
    if(block_write(sb.dir_start, block) < 0) {
        free(tmp_fat);
        close_disk();
        return -1;
    }

    free(tmp_fat);
    close_disk();
    return 0;

}

int mount_fs(char *disk_name) {
    if(mounted) return -1;
    if(open_disk(disk_name) < 0) return -1;

    char block[BLOCK_SIZE];
    if(block_read(0, block) < 0) {
        close_disk();
        return -1;
    }
    memcpy(&sb, block, sizeof(superblock));
    if(sb.id != ID) {
        close_disk();
        return -1;
    }

    fat = malloc(sb.data_blocks * sizeof(int));
    for (int i = 0; i < sb.fat_length; i++) {
        if (block_read(sb.fat_start + i, block) < 0) {
            free(fat);
            fat = NULL;
            close_disk();
            return -1;
        }
        memcpy((((char*)fat) + (i * BLOCK_SIZE)), block, BLOCK_SIZE);
    }

    if(block_read(sb.dir_start, block) < 0) {
        free(fat);
        fat = NULL;
        close_disk();
        return -1;
    }
    memcpy(root_dir, block, sizeof(root_dir));

    for(int i = 0; i < 32; i++) {
        fd_table[i].used = 0;
        fd_table[i].dir_in = -1;
        fd_table[i].offset = 0;
    }

    mounted = 1;
    return 0;
}

int umount_fs(char *disk_name) {
    if(mounted == 0) return -1;

    char block[BLOCK_SIZE];
    memset(block, 0, BLOCK_SIZE);
    memcpy(block, &sb, sizeof(superblock));

    if(block_write(0, block) < 0) {
        free(fat);
        fat = NULL;
        mounted = 0;
        close_disk();
        return -1;
    }

    for (int i = 0; i < sb.fat_length; i++) {
        memcpy(block, (((char*)fat) + (i * BLOCK_SIZE)), BLOCK_SIZE);
        if (block_write(sb.fat_start + i, block) < 0) {
            free(fat);
            fat = NULL;
            mounted = 0;
            close_disk();
            return -1;
        }
    }

    memset(block, 0, BLOCK_SIZE);
    memcpy(block, root_dir, sizeof(root_dir));
    if(block_write(sb.dir_start, block) < 0) {
        free(fat);
        fat = NULL;
        mounted = 0;
        close_disk();
        return -1;
    }

    for (int i = 0; i < 32; i++) {
        fd_table[i].used   = 0;
        fd_table[i].dir_in = -1;
        fd_table[i].offset = 0;
    }

    free(fat);
    fat = NULL;
    mounted = 0;
    if(close_disk() < 0) {
        return -1;
    }
    return 0;
}

int fs_open(char *name) {
    if(!mounted || name == NULL) {
        return -1;
    }

    int in = -1;
    for(int i = 0; i < 64; i++) {
        if(root_dir[i].used && (strcmp(root_dir[i].name, name) == 0)) {
            in = i;
            break;
        }
    }
    if(in == -1) return -1;

    for(int i = 0; i < 32; i++) {
        if(fd_table[i].used == 0) {
            fd_table[i].used = 1;
            fd_table[i].dir_in = in;
            fd_table[i].offset = 0;
            return i;
        }
    }
    return -1;
}

int fs_close(int fildes) {
    if(!mounted || fildes < 0 || fildes >= 32) return -1;
    if(fd_table[fildes].used == 0) return -1;
    fd_table[fildes].dir_in = -1;
    fd_table[fildes].offset = 0;
    fd_table[fildes].used = 0;
    return 0;
}

int fs_create(char *name) {
    if(!mounted || name == NULL || strlen(name) > 15 || strlen(name) == 0) return -1;
    for(int i = 0; i < 64; i++) {
        if(root_dir[i].used && (strcmp(root_dir[i].name, name) == 0)) {
            return -1;
        }
    }

    for(int i = 0; i < 64; i++) {
        if(root_dir[i].used == 0) {
            memset(root_dir[i].name, 0, sizeof(root_dir[i].name));
            memcpy(root_dir[i].name, name, strlen(name));
            root_dir[i].name[strlen(name)] = '\0';
            root_dir[i].used = 1;
            root_dir[i].file_size = 0;
            root_dir[i].head = -1;
            return 0;
        }
    }
    return -1;
}

int fs_delete(char *name) {
    if(!mounted || name == NULL || strlen(name) > 15 || strlen(name) == 0) return -1;
    int in = -1;
    for(int i = 0; i < 64; i++) {
        if(root_dir[i].used && (strcmp(root_dir[i].name, name) == 0)) {
            in = i;
            break;
        }
    }
    if(in == -1) return -1;

    for(int i = 0; i < 32; i++) {
        if(fd_table[i].used && fd_table[i].dir_in == in) {
            return -1;
        }
    }

    while(root_dir[in].head != -1) {
        int next = fat[root_dir[in].head];
        fat[root_dir[in].head] = 0;
        root_dir[in].head = next;
    }
    memset(root_dir[in].name, 0, sizeof(root_dir[in].name));
    root_dir[in].used = 0;
    root_dir[in].file_size = 0;
    root_dir[in].head = -1;
    return 0;
}

int fat_nth_block(int head, int n) {
    for (int i = 0; i < n; i++) {
        if (head == -1) return -1;
        head = fat[head];
    }
    return head;
}

int fs_read(int fildes, void *buf, size_t nbyte) {
    if (!mounted || fildes < 0 || fildes >= 32 || fd_table[fildes].used == 0 || buf == NULL) return -1;
    if (nbyte == 0) return 0;

    directoryentry* d = &root_dir[fd_table[fildes].dir_in];
    if(fd_table[fildes].offset >= d->file_size) return 0;

    int bytes_can_be_read = d->file_size - fd_table[fildes].offset;
    int bytes_to_read;
    if(nbyte < bytes_can_be_read) {
        bytes_to_read = nbyte;
    } else {
        bytes_to_read = bytes_can_be_read;
    }

    char block[BLOCK_SIZE];
    int bytes_so_far = 0;

    while(bytes_so_far < bytes_to_read) {
        int currin = bytes_so_far + fd_table[fildes].offset;
        int blockin = currin / BLOCK_SIZE;
        int blockoffset = currin % BLOCK_SIZE;
        int fatin = fat_nth_block(d->head, blockin);
        if(fatin == -1) break;
        if(block_read(sb.data_start + fatin, block) < 0) {
            break;
        }

        int bytes_just_read = BLOCK_SIZE - blockoffset;
        int remaining_bytes = bytes_to_read - bytes_so_far;
        int bytesincurrchunk;
        if(bytes_just_read < remaining_bytes) {
            bytesincurrchunk = bytes_just_read;
        } else {
            bytesincurrchunk = remaining_bytes;
        }

        memcpy((char*)buf + bytes_so_far, block + blockoffset, bytesincurrchunk);
        bytes_so_far += bytesincurrchunk;
    }
    fd_table[fildes].offset += bytes_so_far;
    return bytes_so_far;
}

int fat_nth_block_extended(int *head, int n) {
    if (*head == -1) {
        for (int i = 0; i < sb.data_blocks; i++) {
            if (fat[i] == 0) {
                fat[i] = -1;
                *head = i;
                break;
            }
        }
        if (*head == -1) return -1;
    }

    int curr = *head;
    for (int i = 0; i < n; i++) {
        if (fat[curr] == -1) {
            int newin = -1;
            for (int j = 0; j < sb.data_blocks; j++) {
                if (fat[j] == 0) {
                    fat[j] = -1;
                    newin = j;
                    break;
                }
            }
            if (newin == -1) return -1;
            fat[curr] = newin;
        }
        curr = fat[curr];
    }
    return curr;
}

int fs_write(int fildes, void *buf, size_t nbyte) {
    if (!mounted || fildes < 0 || fildes >= 32 || fd_table[fildes].used == 0 || buf == NULL) return -1;
    if (nbyte == 0) return 0;

    directoryentry* d = &root_dir[fd_table[fildes].dir_in];

    int space_left_on_disk = sb.data_blocks*BLOCK_SIZE - fd_table[fildes].offset;
    if(space_left_on_disk <= 0) return 0;

    int bytes_to_write;
    if(nbyte < space_left_on_disk) {
        bytes_to_write = nbyte;
    } else {
        bytes_to_write = space_left_on_disk;
    }

    char block[BLOCK_SIZE];
    int bytes_so_far = 0;
    
    while(bytes_so_far < bytes_to_write) {
        int currin = bytes_so_far + fd_table[fildes].offset;
        int blockin = currin / BLOCK_SIZE;
        int blockoffset = currin % BLOCK_SIZE;
        int fatin = fat_nth_block_extended(&d->head, blockin);
        if(fatin == -1) break;

        if(blockoffset > 0 || (bytes_to_write - bytes_so_far) < BLOCK_SIZE) {
            if(block_read(sb.data_start + fatin, block) < 0) {
                break;
            }
        } else {
            memset(block, 0, BLOCK_SIZE);
        }

        int remaining_bytes = bytes_to_write - bytes_so_far;
        int bytes_in_chunk = BLOCK_SIZE - blockoffset;
        int bytes_to_write_in_chunk;
        if(remaining_bytes < bytes_in_chunk) {
            bytes_to_write_in_chunk = remaining_bytes;
        } else {
            bytes_to_write_in_chunk = bytes_in_chunk;
        }

        memcpy(block + blockoffset, (char*)buf + bytes_so_far, bytes_to_write_in_chunk);
        if(block_write(sb.data_start+fatin, block) < 0) {
            break;
        }
        bytes_so_far += bytes_to_write_in_chunk;

    }
    if(bytes_so_far + fd_table[fildes].offset > d->file_size) {
        d->file_size = bytes_so_far + fd_table[fildes].offset;
    }

    fd_table[fildes].offset = bytes_so_far + fd_table[fildes].offset;
    return bytes_so_far;
}

int fs_get_filesize(int fildes) {
    if (!mounted || fildes < 0 || fildes >= 32 || fd_table[fildes].used == 0) return -1;
    return root_dir[fd_table[fildes].dir_in].file_size;
}

int fs_lseek(int fildes, off_t offset) {
    if (!mounted || fildes < 0 || fildes >= 32 || fd_table[fildes].used == 0) return -1;
    if(offset < 0 || offset > root_dir[fd_table[fildes].dir_in].file_size) return -1;
    fd_table[fildes].offset = offset;
    return 0;
}

int fs_truncate(int fildes, off_t length) {
    if (!mounted || fildes < 0 || fildes >= 32 || fd_table[fildes].used == 0) return -1;
    if(length < 0 || length > root_dir[fd_table[fildes].dir_in].file_size) return -1;

    directoryentry* d = &root_dir[fd_table[fildes].dir_in];

    if(length == 0) {
        int curr = d->head;
        while (curr != -1) {
            int next = fat[curr];
            fat[curr] = 0;
            curr = next;
        }
        d->head = -1;
        d->file_size = 0;

        for (int i = 0; i < 32; i++) {
            if(fd_table[i].used && fd_table[i].dir_in == fd_table[fildes].dir_in) {
                if(fd_table[i].offset > 0) {
                    fd_table[i].offset = 0;
                }
            }
        }
        return 0;
    }

    int block_kept_in = fat_nth_block(d->head, (((length + BLOCK_SIZE - 1) / BLOCK_SIZE) - 1));
    if (block_kept_in == -1) return -1;
    int currin = fat[block_kept_in];
    fat[block_kept_in] = -1;
    while(currin != -1) {
        int next = fat[currin];
        fat[currin] = 0;
        currin = next;
    }
    d->file_size = length;
    for(int i = 0; i < 32; i++) {
        if(fd_table[i].used && fd_table[i].dir_in == fd_table[fildes].dir_in) {
            if(fd_table[i].offset > length) {
                fd_table[i].offset = length;
            }
        }
    }
    return 0;

}