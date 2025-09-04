#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include "game_structs.h"
#include "print_output.h"

#define PIPE(fd) socketpair(AF_UNIX, SOCK_STREAM, 0, fd) // don't forget to change 0 with PF_UNIX before submission

typedef struct{
    pid_t pid;
    int fd; 
    char character;
} player_info;

int width, height, streak, player_count;
char **grid;
int filled = 0;
player_info *players;
gd *grid_data;

void create_grid(){
    grid = malloc(height * sizeof(char *));
    for(int i=0; i<height; i++){
        grid[i] = malloc(width * sizeof(char));
        for(int j=0; j<width; j++){
            grid[i][j] = '.';
        }
    }
    players = malloc(sizeof(player_info) * player_count);
    grid_data = malloc(sizeof(gd) * width * height);
}

int is_valid_move(int x, int y){
    return x>=0 && x<width && y>=0 && y<height && grid[y][x] == '.';
}

void send_result(int fd, pid_t pid, int success){
    sm server_message;
    server_message.type = RESULT;
    server_message.success = success;
    server_message.filled_count = filled;

    smp server_message_print;
    server_message_print.process_id = pid;
    server_message_print.server_message = &server_message;

    print_output(NULL, &server_message_print, (gu *)grid_data, filled);
    write(fd, &server_message, sizeof(server_message));

    if(filled > 0){
        write(fd, grid_data, sizeof(gd) * filled);
    }
}

void end_of_game(){
    for(int i=0; i<player_count; i++){
        sm end_message;
        end_message.type = END;
        end_message.success = 0;
        end_message.filled_count = 0;

        smp server_message_print;
        server_message_print.process_id = players[i].pid;
        server_message_print.server_message = &end_message;

        print_output(NULL, &server_message_print, NULL, 0);
        write(players[i].fd, &end_message, sizeof(end_message));
    }
}

int check_win(int x, int y, char ch){
    int x_directions[] = {1, 0, 1, 1}, y_directions[] = {0, 1, 1, -1};
    for(int direction=0; direction<4; direction++){
        int count=1;

        for(int d=1; d<streak; d++){
            int nx=x+x_directions[direction]*d;
            int ny=y+y_directions[direction]*d;
            if(nx>=0 && ny>=0 && nx<width && ny<height && grid[ny][nx]==ch){
                count++;
            }
            else{
                break;
            }
        }

        for(int d=1; d<streak; d++){
            int nx=x-x_directions[direction]*d;
            int ny=y-y_directions[direction]*d;
            if(nx>=0 && ny>=0 && nx<width && ny<height && grid[ny][nx]==ch){
                count++;
            }
            else{ 
                break;
            }
        }

        if(count>=streak){
            return 1;
        }
    }
    return 0;
}

int main(){
    scanf("%d %d %d %d", &width, &height, &streak, &player_count);
    create_grid();

    int(*sockets)[2] = malloc(sizeof(int[2]) * player_count);

    for(int i=0; i<player_count; i++){
        char character;
        int argument_count;
        scanf(" %c %d", &character, &argument_count);

        char **arguments = malloc(sizeof(char *) * (argument_count+2));   // argument_count + 2 --> (path + null)

        char exec_path[256];
        scanf("%s", exec_path);
        arguments[0] = exec_path;

        for(int j=1; j<=argument_count; j++){
            arguments[j] = malloc(64);
            scanf("%s", arguments[j]);
        }
        arguments[argument_count+1] = NULL;


        PIPE(sockets[i]);  // socketpair(AF_UNIX, SOCK_STREAM, PF_UNIX, sockets[i])
        pid_t pid = fork();
        if(pid == 0){  // child process
            dup2(sockets[i][1], STDIN_FILENO);
            dup2(sockets[i][1], STDOUT_FILENO);
            for(int k=0; k<=i; k++){
                close(sockets[k][0]);
                close(sockets[k][1]);
            }
            execv(exec_path, arguments);
            perror("execv failed");
            exit(1);
        }

        players[i].pid = pid;
        players[i].fd = sockets[i][0];
        players[i].character = character;
        close(sockets[i][1]);

        for(int l=1; l<=argument_count; l++){
            free(arguments[l]);
        }
        free(arguments);
    }

    struct pollfd *fds = malloc(sizeof(struct pollfd) * player_count);
    for(int i=0; i<player_count; i++){
        fds[i].fd = players[i].fd;
        fds[i].events = POLLIN;
    }

    int game_over=0;
    char winner=0;

    while(!game_over){
        poll(fds, player_count, 1);
        for(int i=0; i<player_count; i++){
            if(fds[i].revents & POLLIN){
                cm client_message;
                ssize_t r = read(players[i].fd, &client_message, sizeof(client_message));
                if(r<=0){
                    continue;
                }

                cmp client_message_print;
                client_message_print.process_id = players[i].pid;
                client_message_print.client_message = &client_message;
                print_output(&client_message_print, NULL, NULL, 0);

                if(client_message.type == START){
                    send_result(players[i].fd, players[i].pid, 0);
                } 
                else if(client_message.type == MARK){
                    int x = client_message.position.x;
                    int y = client_message.position.y;
                    int valid = is_valid_move(x, y);
                    if(valid){
                        grid[y][x] = players[i].character;
                        grid_data[filled].position = client_message.position;
                        grid_data[filled].character = players[i].character;
                        filled++;
                        if(check_win(x, y, players[i].character)){
                            game_over=1;
                            winner=players[i].character;
                        } 
                        else if(filled==width*height){
                            game_over=1;
                        }
                    }
                    send_result(players[i].fd, players[i].pid, valid);
                }
            }
        }
    }

    end_of_game();

    if(winner){
        printf("Winner: Player%c\n", winner);
    }
    else{
        printf("Draw\n");
    }

    // cleaning
    for(int i=0; i<player_count; i++){
        close(players[i].fd);
        waitpid(players[i].pid, NULL, 0);
    }
    for(int i=0; i<height; i++){
        free(grid[i]);
    }
    free(grid);
    free(players);
    free(grid_data);
    free(sockets);
    free(fds);
    
    return 0;
}