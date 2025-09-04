#include "ext2fs.h"
#include "ext2fs_print.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <vector>
#include <string>
#include <map>
#include <set>

struct Action {
    uint32_t timestamp;
    std::string action;
    std::vector<std::string> args;
    std::vector<uint32_t> affected_dirs;
    std::vector<uint32_t> affected_inodes;
};

struct DirectoryEntry {
    uint32_t inode;
    std::string name;
    bool is_ghost;
    uint8_t file_type;
};

int fd;
struct ext2_super_block super_block;
std::vector<struct ext2_block_group_descriptor> bgd_table;
uint32_t block_size;
std::map<uint32_t, struct ext2_inode> inode_cache;
std::vector<Action> actions;

void read_data(off_t offset, void* buffer, size_t size) {
    if (lseek(fd, offset, SEEK_SET) == -1) {
        ext2_perror("lseek");
        exit(1);
    }
    if (read(fd, buffer, size) != (ssize_t)size) { 
        ext2_perror("read");
        exit(1);
    }
}

uint32_t get_block_group(uint32_t inode_num) {
    return (inode_num - 1) / super_block.inodes_per_group;
}

struct ext2_inode read_inode(uint32_t inode_num) {
    std::map<uint32_t, struct ext2_inode>::iterator it; 
    it = inode_cache.find(inode_num);

    if (it != inode_cache.end()) {
        return it->second;
    }

    uint32_t bg = get_block_group(inode_num);
    uint32_t index = (inode_num - 1) % super_block.inodes_per_group;
    off_t offset = bgd_table[bg].inode_table * block_size + index * super_block.inode_size; 

    struct ext2_inode inode;
    read_data(offset, &inode, sizeof(struct ext2_inode));
    inode_cache[inode_num] = inode;
    return inode;
}

void read_block(uint32_t block_num, void* buffer) {
    if (block_num == 0) return;
    read_data(block_num * block_size, buffer, block_size);
}

void read_indirect_block(uint32_t block_num, char* buffer, std::vector<DirectoryEntry>& entries, uint32_t level) {
    if (block_num == 0 || level > 3) {
        return;
    }

    read_block(block_num, buffer);
    uint32_t* pointers = (uint32_t*)buffer;
    uint32_t num_pointers = block_size / sizeof(uint32_t);

    for (uint32_t i = 0; i < num_pointers; ++i) {
        if (pointers[i] == 0) {
            continue;
        }
        if (level == 1) {
            char* dir_block = (char*)malloc(block_size);
            read_block(pointers[i], dir_block);
            uint32_t offset = 0;

            while (offset < block_size) {
                struct ext2_dir_entry* dir = (struct ext2_dir_entry*)(dir_block + offset);
                if (dir->length == 0) {
                    break;
                }
                if (dir->inode != 0 && dir->name_length > 0) {
                    std::string name(dir->name, dir->name_length);
                    if (name != "." && name != "..") {
                        DirectoryEntry entry = {dir->inode, name, false, dir->file_type};
                        entries.push_back(entry);
                    }
                }
                uint32_t actual_length = EXT2_DIR_LENGTH(dir->name_length);
                if (dir->length > actual_length) {
                    uint32_t ghost_offset = offset + actual_length;
                    while (ghost_offset < offset + dir->length) {
                        struct ext2_dir_entry* ghost = (struct ext2_dir_entry*)(dir_block + ghost_offset);
                        if (ghost->inode != 0 && ghost->name_length > 0) {
                            std::string name(ghost->name, ghost->name_length);
                            if (name != "." && name != "..") {
                                DirectoryEntry entry = {ghost->inode, name, true, ghost->file_type};
                                entries.push_back(entry);
                            }
                        }
                        ghost_offset += EXT2_DIR_LENGTH(ghost->name_length);
                    }
                }
                offset += dir->length;
            }
            free(dir_block);
        } 
        else {
            read_indirect_block(pointers[i], buffer, entries, level - 1);
        }
    }
}

std::vector<DirectoryEntry> get_directory_entries(uint32_t inode_num) {
    std::vector<DirectoryEntry> entries;
    struct ext2_inode inode = read_inode(inode_num);
    if (!(inode.mode & EXT2_I_DTYPE)) {
        return entries;
    }

    char* block = (char*)malloc(block_size);
    if (!block) {
        ext2_perror("malloc");
        exit(1);
    }

    for (int i = 0; i < EXT2_NUM_DIRECT_BLOCKS; ++i) {
        if (inode.direct_blocks[i] == 0) {
            continue;
        }
        read_block(inode.direct_blocks[i], block);
        uint32_t offset = 0;

        while (offset < block_size) {
            struct ext2_dir_entry* dir = (struct ext2_dir_entry*)(block + offset);
            if (dir->length == 0) {
                break;
            }

            if (dir->inode != 0 && dir->name_length > 0) {
                std::string name(dir->name, dir->name_length);
                if (name != "." && name != "..") {
                    DirectoryEntry entry = {dir->inode, name, false, dir->file_type};
                    entries.push_back(entry);
                }
            }

            uint32_t actual_length = EXT2_DIR_LENGTH(dir->name_length);
            if (dir->length > actual_length) {
                uint32_t ghost_offset = offset + actual_length;
                while (ghost_offset < offset + dir->length) {
                    struct ext2_dir_entry* ghost = (struct ext2_dir_entry*)(block + ghost_offset);
                    if (ghost->inode != 0 && ghost->name_length > 0) {
                        std::string name(ghost->name, ghost->name_length);
                        if (name != "." && name != "..") {
                            DirectoryEntry entry = {ghost->inode, name, true, ghost->file_type};
                            entries.push_back(entry);
                        }
                    }
                    ghost_offset += EXT2_DIR_LENGTH(ghost->name_length);
                }
            }
            offset += dir->length;
        }
    }

    if (inode.single_indirect) {
        read_indirect_block(inode.single_indirect, block, entries, 1);
    }
    if (inode.double_indirect) {
        read_indirect_block(inode.double_indirect, block, entries, 2);
    }
    if (inode.triple_indirect) {
        read_indirect_block(inode.triple_indirect, block, entries, 3);
    }
    
    free(block);
    return entries;
}

void print_hierarchy(uint32_t inode_num, int depth, const std::string& path, std::vector<std::string>& output_lines) {
    struct ext2_inode inode = read_inode(inode_num);
    if (!(inode.mode & EXT2_I_DTYPE)) {
        return;
    }

    if (inode_num == EXT2_ROOT_INODE) {
        std::string prefix(depth, '-');
        output_lines.push_back(prefix + " " + std::to_string(inode_num) + ":root/");
        depth++;
    }

    std::vector<DirectoryEntry> entries = get_directory_entries(inode_num);
    std::vector<DirectoryEntry>::const_iterator it;
    for (it = entries.begin(); it != entries.end(); ++it) {
        const DirectoryEntry& entry = *it;
        std::string prefix(depth, '-');
        std::string entry_str = std::to_string(entry.inode) + ":" + entry.name + (entry.file_type == EXT2_D_DTYPE ? "/" : "");
        if (entry.is_ghost) {
            entry_str = "(" + entry_str + ")";
        }
        output_lines.push_back(prefix + " " + entry_str);

        if (entry.file_type == EXT2_D_DTYPE && !entry.is_ghost) {
            std::string new_path = (path == "/" ? "" : path) + "/" + entry.name;
            print_hierarchy(entry.inode, depth + 1, new_path, output_lines);
        }
    }
}

bool compare_actions(const Action& a, const Action& b) {
    return a.timestamp < b.timestamp;
}

void build_paths(uint32_t inode_num, const std::string& path, std::map<uint32_t, std::vector<std::pair<uint32_t, std::string> > >& inode_to_paths, std::map<uint32_t, std::string>& current_paths, std::map<uint32_t, int>& inode_link_counts) {
    std::vector<DirectoryEntry> entries = get_directory_entries(inode_num);
    std::vector<DirectoryEntry>::const_iterator it;
    for (it = entries.begin(); it != entries.end(); ++it) {
        const DirectoryEntry& entry = *it;
        std::string full_path = (path.empty() ? "/" : path + "/") + entry.name;
        inode_to_paths[entry.inode].push_back(std::make_pair(inode_num, full_path));
        inode_link_counts[entry.inode]++;
        if (!entry.is_ghost) {
            current_paths[entry.inode] = full_path;
        }
        if (entry.file_type == EXT2_D_DTYPE) {
            build_paths(entry.inode, full_path, inode_to_paths, current_paths, inode_link_counts);
        }
    }
}

void reconstruct_history() {
    std::map<uint32_t, std::vector<std::pair<uint32_t, std::string> > > inode_to_paths;
    std::map<uint32_t, std::string> current_paths;
    std::map<uint32_t, int> inode_link_counts;
    std::map<uint32_t, uint32_t> dir_mod_times;

    for (uint32_t inode_num = 1; inode_num <= super_block.inode_count; ++inode_num) {
        struct ext2_inode inode = read_inode(inode_num);
        if (inode.mode & EXT2_I_DTYPE) {
            dir_mod_times[inode_num] = inode.modification_time;
        }
    }

    build_paths(EXT2_ROOT_INODE, "", inode_to_paths, current_paths, inode_link_counts);

    for (uint32_t inode_num = EXT2_ROOT_INODE; inode_num <= super_block.inode_count; ++inode_num) {
        struct ext2_inode inode = read_inode(inode_num);
        if (inode.mode == 0) {
            continue;
        }

        // touch or mkdir
        if (inode.access_time != 0 && inode_to_paths.count(inode_num)) {
            Action action;
            action.timestamp = inode.access_time;
            action.action = (inode.mode & EXT2_I_DTYPE) ? "mkdir" : "touch";
            action.affected_inodes.push_back(inode_num);
            std::vector<std::pair<uint32_t, std::string> >& paths = inode_to_paths[inode_num];
            if (!paths.empty()) {
                uint32_t parent = paths[0].first;
                if (dir_mod_times[parent] >= inode.access_time) {
                    action.args.push_back(paths[0].second);
                    action.affected_dirs.push_back(parent);
                } 
                else {
                    action.args.push_back("?");
                    action.affected_dirs.push_back(0);
                }
            } 
            else {
                action.args.push_back("?");
                action.affected_dirs.push_back(0);
            }
            actions.push_back(action);
        }

        // rm or rmdir
        if (inode.deletion_time != 0) {
            Action action;
            action.timestamp = inode.deletion_time;
            action.action = (inode.mode & EXT2_I_DTYPE) ? "rmdir" : "rm";
            action.affected_inodes.push_back(inode_num);
            if (inode_to_paths.count(inode_num)) {
                uint32_t latest_time = 0;
                std::string selected_path;
                uint32_t selected_dir = 0;
                std::vector<std::pair<uint32_t, std::string> >& paths = inode_to_paths[inode_num];
                std::vector<std::pair<uint32_t, std::string> >::const_iterator paths_it;
                for (paths_it = paths.begin(); paths_it != paths.end(); ++paths_it) {
                    const std::pair<uint32_t, std::string>& p = *paths_it;
                    uint32_t mod_time = dir_mod_times[p.first];
                    if (mod_time >= latest_time) {
                        latest_time = mod_time;
                        selected_path = p.second;
                        selected_dir = p.first;
                    }
                }
                action.args.push_back(selected_path);
                action.affected_dirs.push_back(selected_dir);
            } 
            else {
                action.args.push_back("?");
                action.affected_dirs.push_back(0);
            }
            actions.push_back(action);
        }

        // mv
        if (inode_link_counts[inode_num] > 1) {
            std::vector<std::pair<uint32_t, std::string> > paths = inode_to_paths[inode_num];
            if (paths.size() < 2) {
                continue;
            }
           
            for (size_t i = 0; i < paths.size() - 1; ++i) {
                Action action;
                action.action = "mv";
                action.affected_inodes.push_back(inode_num);
                action.args.push_back(paths[i].second);
                action.args.push_back(paths[i + 1].second);
                action.affected_dirs.push_back(paths[i].first);
                action.affected_dirs.push_back(paths[i + 1].first);
                uint32_t mod_time = dir_mod_times[paths[i + 1].first];
                action.timestamp = (mod_time == inode.change_time || i == paths.size() - 2) ? inode.change_time : 0;
                actions.push_back(action);
            }
        }
    }
    std::sort(actions.begin(), actions.end(), compare_actions);
}

void print_history(FILE* history_fp) {
    std::vector<Action>::const_iterator it = actions.begin();
    if (it == actions.end()) {
        return;
    } 

    const Action& first_action = *it;
    fprintf(history_fp, "%s %s [", first_action.timestamp == 0 ? "?" : std::to_string(first_action.timestamp).c_str(), first_action.action.c_str());
    
    for (std::vector<std::string>::const_iterator arg_it = first_action.args.begin(); arg_it != first_action.args.end(); ++arg_it) {
        fprintf(history_fp, "%s", arg_it->c_str());
        if (arg_it + 1 != first_action.args.end()) {
            fprintf(history_fp, " ");
        }    
    }

    fprintf(history_fp, "] [");
    for (std::vector<uint32_t>::const_iterator dir_it = first_action.affected_dirs.begin(); dir_it != first_action.affected_dirs.end(); ++dir_it) {
        fprintf(history_fp, "%s", (*dir_it == 0 ? "?" : std::to_string(*dir_it).c_str()));
        if (dir_it + 1 != first_action.affected_dirs.end()) {
            fprintf(history_fp, " ");
        }
    }

    fprintf(history_fp, "] [");
    for (std::vector<uint32_t>::const_iterator inode_it = first_action.affected_inodes.begin(); inode_it != first_action.affected_inodes.end(); ++inode_it) {
        fprintf(history_fp, "%u", *inode_it);
        if (inode_it + 1 != first_action.affected_inodes.end()) {
            fprintf(history_fp, " ");
        }
    }
    fprintf(history_fp, "]");

    for (++it; it != actions.end(); ++it) {
        const Action& action = *it;
        fprintf(history_fp, "\n%s %s [", action.timestamp == 0 ? "?" : std::to_string(action.timestamp).c_str(), action.action.c_str());

        for (std::vector<std::string>::const_iterator arg_it = action.args.begin(); arg_it != action.args.end(); ++arg_it) {
            fprintf(history_fp, "%s", arg_it->c_str());
            if (arg_it + 1 != action.args.end()) {
                fprintf(history_fp, " ");
            }
        }

        fprintf(history_fp, "] [");
        for (std::vector<uint32_t>::const_iterator dir_it = action.affected_dirs.begin(); dir_it != action.affected_dirs.end(); ++dir_it) {
            fprintf(history_fp, "%s", (*dir_it == 0 ? "?" : std::to_string(*dir_it).c_str()));
            if (dir_it + 1 != action.affected_dirs.end()) {
                fprintf(history_fp, " ");
            }
        }

        fprintf(history_fp, "] [");
        for (std::vector<uint32_t>::const_iterator inode_it = action.affected_inodes.begin(); inode_it != action.affected_inodes.end(); ++inode_it) {
            fprintf(history_fp, "%u", *inode_it);
            if (inode_it + 1 != action.affected_inodes.end()) {
                fprintf(history_fp, " ");
            }
        }
        fprintf(history_fp, "]");
    }
}

int main(int argc, char* argv[]) {
    if (argc != 4) {
        fprintf(stderr, "Usage: %s image_location state_output history_output\n", argv[0]);
        return 1;
    }

    fd = open(argv[1], O_RDONLY);
    if (fd == -1) {
        ext2_perror("open");
        return 1;
    }

    read_data(EXT2_SUPER_BLOCK_POSITION, &super_block, sizeof(struct ext2_super_block));

    if (super_block.magic != EXT2_SUPER_MAGIC) {
        fprintf(stderr, "Not an ext2 file system\n");
        close(fd);
        return 1;
    }

    block_size = EXT2_UNLOG(super_block.log_block_size);
    uint32_t num_groups = CEIL(super_block.block_count, super_block.blocks_per_group);
    bgd_table.resize(num_groups);
    read_data((super_block.first_data_block + 1) * block_size, bgd_table.data(), num_groups * sizeof(struct ext2_block_group_descriptor));

    FILE* state_fp = fopen(argv[2], "w");
    FILE* history_fp = fopen(argv[3], "w");
    if (!state_fp || !history_fp) {
        ext2_perror("fopen");
        close(fd);
        return 1;
    }

    std::vector<std::string> output_lines;
    print_hierarchy(EXT2_ROOT_INODE, 1, "", output_lines);
    for (size_t i = 0; i < output_lines.size(); ++i) {
        fprintf(state_fp, "%s", output_lines[i].c_str());
        if (i + 1 < output_lines.size()) {
            fprintf(state_fp, "\n");
        }
    }

    reconstruct_history();
    print_history(history_fp);

    fclose(state_fp);
    fclose(history_fp);
    close(fd);
    return 0;
}