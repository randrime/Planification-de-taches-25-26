#include <stdint.h>
#include <unistd.h>
#include <stdio.h>   
#include <stdlib.h>
#include <endian.h>
#include <fcntl.h>
#include <time.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <pwd.h>
#include <arpa/inet.h>
#include <getopt.h>


#include "request.h"
#include "util.h"
#include "exec.h"
#include "types.h"
#include "communication.h"

static char *run_dir = NULL; //répertoire d'exécution qui sert à construire le chemin des tubes
static char *pipes_dir = NULL;
static int foreground = 0; // pour -F
static communication_pipes *pipes = NULL;


static const char *get_user_name(void){
    const char *user = getenv("USER");
    if(user){
		return user;
	}
    struct passwd *pw = getpwuid(getuid());
    return pw ? pw->pw_name : "unknown";
}

void create_dir(const char *path);
char *default_run_dir(void){
    static char path[256];
    snprintf(path, sizeof(path), "/tmp/%s/erraid", get_user_name());
    return path;
}

char *default_pipes_dir(const char *run_dir){
    static char path[256];
    snprintf(path, sizeof(path), "%s/pipes", run_dir);
    return path;
}



//fonction pour lire le fichier timing
int read_timing(uint64_t task_id){
	char path[100]; //pour sotcker le chemin du fichier
	int fd; //descripteur pour le fichier timing
	uint64_t min;
	uint32_t hrs;
	uint16_t days;
	
	sprintf(path,"tasks/%lu/timing",task_id);//chemin
	fd = open(path, O_RDONLY); 
	if(fd<0){
		return -1;
	}

	//lecture minutes sur 8 octets
	if(read(fd,&min,8) != 8){
		close(fd);
		return -1;
	}
	//lecture heures sur 4 octets
	if(read(fd,&hrs,4) != 4){
		close(fd);
		return -1;
	}
	//lecture jours sur 1 octet
	if(read(fd,&days,1)!=1){
		close(fd);
		return -1;
	}

	close(fd);

	//conversion big-endian en little-endian
	int minutes = be64toh(min);
	int hours = be32toh(hrs);

	printf("minutes : %u\n heures : %u\n jour : %u\n", minutes,hours,days);

	return 0;
}

//fonction pour lire les fichiers times-exitcodes
int read_times_exitcodes(uint64_t task_id){
	char path[100];
	int fd; //descripteur pour le fichier times-exitcodes

	sprintf(path, "tasks/%lu/times-exitcodes",task_id);

	fd = open(path,O_RDONLY);
	if(fd<0){
		write_all(pipes->reply_fd, "ERNF", 4);
        close(pipes->reply_fd);
        pipes->reply_fd = -1;
        close(fd);
		printf("tâche jamais exécutée\n");
		return -1;
	}

	//récupérer taille fichier
	struct stat st;
	fstat(fd,&st);
	off_t size=st.st_size;

	printf("taille du fichier %lu\n",size);

	//calculer le nombre d'exécutions (10 octets par exécutrion)
	int count = size/10;
	printf("nb d'exécutions détectées : %d\n",count);

	if(count==0){
		close(fd);
		return -1;
	}
    char *dates=malloc(count*10);
	if (!dates) { perror("malloc"); close(fd); return -1; }
	memset(dates, 0, count*10);


	int pos_dates=0;

	if(!dates){
		perror("malloc date");
		close(fd);
		return -1;
	}
	// Tableaux pour stocker temps et exitcodes
    int64_t *times = malloc(count * sizeof(int64_t));
    uint16_t *exitcodes = malloc(count * sizeof(uint16_t));
    if (!times || !exitcodes) { perror("malloc"); close(fd); return -1; }

	//lecture chaque exécution
	for(int i =0; i<count; i++){
		int64_t time_bigendian; //lire le champ TIME
		uint16_t exitcode_bigendian; //lire le champ EXITCODE

		//lecture des octets correspondant à chaque champ
		if(read(fd,&time_bigendian,8) != 8){
			close(fd);
			free(dates);
			return -1;
		}

		if(read(fd,&exitcode_bigendian, 2) !=2){
			close(fd);
			free(dates);
			return -1;
		}
		times[i] = be64toh(time_bigendian);
        exitcodes[i] = be16toh(exitcode_bigendian);
		//conversions
		uint16_t exitcode = be16toh(exitcode_bigendian);
		exitcode_bigendian = htobe16(exitcode);

		int64_t time = be64toh(time_bigendian);
		time_bigendian = htobe64(time); 
		memcpy(dates+i*10,&time_bigendian,8);
		memcpy(dates + i*10 + 8, &exitcode_bigendian, 2);

	}
	if(pipes && pipes->reply_fd >= 0){
		uint32_t count_be = htobe32(count);

		write_all(pipes->reply_fd, "OK", 2);
		write_all(pipes->reply_fd, &count_be, 4);
		write_all(pipes->reply_fd, dates, count*10);
		//close(pipes->reply_fd);
		//pipes->reply_fd = -1;
    }


    free(times);
    free(exitcodes);


	free(dates);
	close(fd);
	
	return 0;
}

int read_text_file(const char *path, char *buf, size_t size){
	int fd = open(path, O_RDONLY);	
	if(fd < 0){
		return -1;
	}	

	ssize_t r = read(fd, buf, size -1);
	close(fd);
	if(r < 0){
		return -1;
	}
	buf[r] = '\0'; //fin de la chaîne

	if(r > 0 && buf[r - 1] == '\n'){
		buf[r - 1] = '\0'; //supprimer le saut de ligne final
	}
	return 0;
}

size_t calculate_command_size(command_type *cmd) {
    size_t size = 2 + 4; // type_be + argc_be
    if (cmd->type == 0x5349) {
        for (uint32_t i = 0; i < cmd->argc; i++) {
            if (cmd->argv && cmd->argv[i]) {
                size += 4 + strlen(cmd->argv[i]);
            }
        }
    } else if (cmd->type == 0x5351) {
        for (uint32_t i = 0; i < cmd->argc; i++) {
            size += calculate_command_size(&cmd->sous_commandes[i]);
        }
    }
    return size;
}

void append_command(char *buffer, size_t *pos, command_type *cmd) {
    uint16_t type_be = htobe16(cmd->type);
    memcpy(buffer + *pos, &type_be, 2);
    *pos += 2;

    uint32_t argc_be = htobe32(cmd->argc);
    memcpy(buffer + *pos, &argc_be, 4);
    *pos += 4;

    if (cmd->type == 0x5349) { // simple
        for (uint32_t i = 0; i < cmd->argc; i++) {
            if (cmd->argv && cmd->argv[i]) {
                uint32_t len_be = htobe32(strlen(cmd->argv[i]));
                memcpy(buffer + *pos, &len_be, 4);
                *pos += 4;
                memcpy(buffer + *pos, cmd->argv[i], strlen(cmd->argv[i]));
                *pos += strlen(cmd->argv[i]);
            }
        }
    } else if (cmd->type == 0x5351) { // sequence
        for (uint32_t i = 0; i < cmd->argc; i++) {
            append_command(buffer, pos, &cmd->sous_commandes[i]);
        }
    }
}

void list(void) {
    if (tasks_count == 0) {
        send_reply(pipes, 0x4f4b /*OK*/, NULL, 0);
        return;
    }

    // Calculer la taille totale du buffer
    size_t total_size = 4; // num_tasks_be
    for (size_t i = 0; i < tasks_count; i++) {
        task_type *task = &tasks[i];
        total_size += 8 + 8 + 4 + 1; // id_be, type_be, minutes_be, hours_be, daysofweek
        total_size += calculate_command_size(&task->cmd);
    }

    // Allouer le buffer
    char *buffer = malloc(total_size);
    if (!buffer) {
        perror("malloc buffer list");
        return;
    }
    size_t pos = 0;

    // num_tasks
    uint32_t num_tasks_be = htobe32(tasks_count);
    memcpy(buffer + pos, &num_tasks_be, 4);
    pos += 4;

    // Pour chaque tâche
    for (size_t i = tasks_count; i > 0; i--) {
        task_type *task = &tasks[i - 1];

        // id
        uint64_t id_be = htobe64(task->id);
        memcpy(buffer + pos, &id_be, 8);
        pos += 8;

        // type
      	// uint16_t type_be = htobe16(task->cmd.type);
		// memcpy(buffer + pos, &type_be, 2);
		// pos += 2;


        // minutes
        uint64_t minutes_be = htobe64(task->timing.minutes);
        memcpy(buffer + pos, &minutes_be, 8);
        pos += 8;

        // hours
        uint32_t hours_be = htobe32(task->timing.hours);
        memcpy(buffer + pos, &hours_be, 4);
        pos += 4;

        // daysofweek
        memcpy(buffer + pos, &task->timing.daysofweek, 1);
        pos += 1;

        // Command data
        append_command(buffer, &pos, &task->cmd);
    }

    // Envoyer
    send_reply(pipes, 0x4f4b /*OK*/, buffer, pos);
    free(buffer);
}
void create(void){
	//variables pour stocker les données lues en big endian dans le tube
	uint64_t min_be;
    uint32_t hrs_be;
    uint8_t days;
    uint16_t type_be;
    uint32_t argc_be; 
    
    //on lit les parametres envoyés par le client
    if(read_all(pipes->request_fd, &min_be, 8)!=8) return;
    if(read_all(pipes->request_fd, &hrs_be, 4)!=4) return;
    if(read_all(pipes->request_fd, &days, 1)!=1) return;
    if(read_all(pipes->request_fd, &type_be, 2)!=2) return;
    if(read_all(pipes->request_fd, &argc_be, 4)!=4) return;

    uint32_t argc = be32toh(argc_be);
    char **argv = malloc(sizeof(char*)*argc);
    
    for(uint32_t i=0; i<argc; i++){
        uint32_t len_be; //pour stocker la taille de l'argument lu
        if(read_all(pipes->request_fd, &len_be, 4) != 4) return;
        uint32_t len=be32toh(len_be);
        
		//on alloue la mémoire puis on lit l'arg
        argv[i]=malloc(len+1); 
        if(read_all(pipes->request_fd, argv[i], len)!=len) return;
        argv[i][len]='\0';
    }

    //on trouve un indice libre
    uint64_t new_id = 0;
    for(size_t i=0; i<tasks_count; i++){
        if(tasks[i].id >= new_id){
			new_id = tasks[i].id+1;
		}
    }

    //on initialise tous les champs de la tahce
    task_type t;
    t.id = new_id;
    t.timing.minutes = be64toh(min_be);
    t.timing.hours = be32toh(hrs_be);
    t.timing.daysofweek = days;
    t.cmd.type = be16toh(type_be);
    t.cmd.argc = argc;
    t.cmd.argv = argv;
    t.cmd.sous_commandes = NULL;
    t.times_exitcodes_path = NULL;

    add_task(&t); //on l'ajoute au tableau tasks

    //la reponse au client
    char msg[64];
    snprintf(msg, sizeof(msg), "%lu", new_id);
    send_reply_with_length(pipes, 0x4f4b, msg, strlen(msg)); //on envoie OK

    printf("Tâche %lu créée\n", new_id);
}

void combine(void){
	//lire type
	uint16_t type_be;
	if(read_all(pipes->request_fd, &type_be, 2)!=2) {
		fprintf(stderr, "lecture type combine\n");
		return;
	}
	uint16_t type = be16toh(type_be);

	//lire timing
	uint64_t min_be;
	uint32_t hrs_be;
	uint8_t days;
	if(read_all(pipes->request_fd, &min_be, 8)!=8){
		fprintf(stderr, "lecture minutes combine\n");
		return;
	}
	if(read_all(pipes->request_fd, &hrs_be, 4)!=4) {
		fprintf(stderr, "lecture heures combine\n");
		return;
	}
	if(read_all(pipes->request_fd, &days, 1)!=1) {
		fprintf(stderr, "lecture jours combine\n");
		return;
	}

	// lire nb taches
	uint32_t n_be;
	if(read_all(pipes->request_fd, &n_be, 4)!=4) {
		fprintf(stderr, "lecture nombre de tâches combine\n");
		return;
	}
	uint32_t n = be32toh(n_be);
	if(n == 0) {
		fprintf(stderr, "aucun ID combine\n");
		return;
	}

	//on lit les id des tâches
	uint64_t *taskids = malloc(sizeof(uint64_t)*n);
	if(!taskids) {
		fprintf(stderr, "malloc taskids combine\n");
		return;
	}
	for(uint32_t i=0; i<n; i++){
		uint64_t tid_be;
		if(read_all(pipes->request_fd, &tid_be, 8)!=8) {
			fprintf(stderr, "lecture taskid combine %u\n", i);
			free(taskids);
			return;
		}
		taskids[i] = be64toh(tid_be);
	}

	//tab sous-commandes
	command_type *subs = malloc(sizeof(command_type)*n);
	if(!subs) {
		fprintf(stderr, "malloc sous commandes combien\n");
		free(taskids);
		return;
	}
	for(uint32_t i=0; i<n; i++){
		size_t found = 0;
		for(found=0; found<tasks_count; found++){
			if(tasks[found].id == taskids[i]) break;
		}
		if(found == tasks_count){
			fprintf(stderr, "id introuvable combine\n", taskids[i]);
			free(taskids);
			free(subs);
			return;
		}
		subs[i] = tasks[found].cmd;
	}
	//creer nouvelle commande sequentielle
	command_type cmd;
	cmd.type = 0x5351; //TYPE_SQ
	cmd.argc = n;
	cmd.sous_commandes = subs;
	cmd.argv = NULL;
	//trouver id disponible
	uint64_t new_id = 0;
	for(size_t i=0; i<tasks_count; i++){
		if(tasks[i].id >= new_id){
			new_id = tasks[i].id+1;
		}
	}
	//initialiser les champs de la task
	task_type t;
	t.id = new_id;
	t.timing.minutes = be64toh(min_be);
	t.timing.hours = be32toh(hrs_be);
	t.timing.daysofweek = days;
	t.cmd = cmd;
	t.times_exitcodes_path = NULL;

	add_task(&t);

	char msg[64];
	snprintf(msg, sizeof(msg), "%lu", new_id);
	send_reply_with_length(pipes, 0x4f4b, msg, strlen(msg));

	if(type == TYPE_PI) {
		printf("Tâche pipeline %lu créée\n", new_id);
	} else {
		printf("Tâche séquentielle %lu créée\n", new_id);
	}

	free(taskids);
}

//creer tache pipeline
void combine_pipeline(uint64_t *taskids, uint32_t n, uint64_t minutes, uint32_t hours, uint8_t days) {
	if (n == 0) {
		fprintf(stderr, "aucun ID pipeline\n");
		return;
	}
	//recuper les commandes a enchainer
	command_type *subs = malloc(sizeof(command_type) * n);
	if (!subs) {
		fprintf(stderr, "malloc sous_commandes pipeline\n");
		return;
	}
	for (uint32_t i = 0; i < n; i++) {
		size_t found = 0;
		for (found = 0; found < tasks_count; found++) {
			if (tasks[found].id == taskids[i]) break;
		}
		if (found == tasks_count) {
			fprintf(stderr, "id introuvable pipeline %lu\n", taskids[i]);
			free(subs);
			return;
		}
		subs[i] = tasks[found].cmd;
	}
	//creer commande pipeline
	command_type cmd;
	cmd.type = TYPE_PI;
	cmd.argc = n;
	cmd.sous_commandes = subs;
	cmd.argv = NULL;
	//trouger id dispo
	uint64_t new_id = 0;
	for (size_t i = 0; i < tasks_count; i++) {
		if (tasks[i].id >= new_id) {
			new_id = tasks[i].id + 1;
		}
	}
	//innitailiser task
	task_type t;
	t.id = new_id;
	t.timing.minutes = minutes;
	t.timing.hours = hours;
	t.timing.daysofweek = days;
	t.cmd = cmd;
	t.times_exitcodes_path = NULL;
	add_task(&t);
	char msg[64];
	snprintf(msg, sizeof(msg), "%lu", new_id);
	send_reply_with_length(pipes, 0x4f4b, msg, strlen(msg));
	printf("Tâche pipeline %lu créée\n", new_id);
	free(taskids);

}
void free_command(command_type *cmd){
    if(cmd->type == 0x5349){ // simple
        if(cmd->argv){
            for(uint32_t i = 0; i < cmd->argc; i++) free(cmd->argv[i]);
            free(cmd->argv);
        }
    } else if(cmd->type == 0x5351){ // sequence
        for(uint32_t i = 0; i < cmd->argc; i++){
            free_command(&cmd->sous_commandes[i]);
        }
        free(cmd->sous_commandes);
    }
}

void remove_task(uint64_t task_id){
    size_t i;
    int found = 0;

    for(i = 0; i < tasks_count; i++){
        if(tasks[i].id == task_id){
            found = 1;
            break;
        }
    }

    if(!found){
        uint16_t anstype = htobe16(0x4552); // ER
        uint16_t errcode = htobe16(0x4e46); // NF
        write_all(pipes->reply_fd, &anstype, sizeof(anstype));
        write_all(pipes->reply_fd, &errcode, sizeof(errcode));
        //close(pipes->reply_fd);
        //pipes->reply_fd = -1;
        return;
    }

    // libération mémoire récursive
    free_command(&tasks[i].cmd);

    // Supprimer la tâche du tableau
    if(i != tasks_count - 1){
        memmove(&tasks[i], &tasks[i+1], (tasks_count - i - 1) * sizeof(task_type));
    }
    tasks_count--;

    // réponse OK
    uint16_t anstype = htobe16(0x4f4b); // OK
    write_all(pipes->reply_fd, &anstype, sizeof(anstype));
    //close(pipes->reply_fd);
    //pipes->reply_fd = -1;

    printf("Tâche %lu supprimée\n", task_id);
}



void times_exitcodes(uint64_t task_id){
	printf("TIMES_EXITCODES\n");
	read_times_exitcodes(task_id);
}

void print_stdout(uint64_t task_id){
	printf("STDOUT\n");
	char path[128]; 
	sprintf(path,"tasks/%lu/stdout", task_id); //on met dans path le chemin du fichier stdout de la tâche
	
	int fd = open(path, O_RDONLY); //descripteur pour le fichier stdout
	if(fd < 0){
        write_all(pipes->reply_fd, "ERNR", 4);
        //close(pipes->reply_fd);
        //pipes->reply_fd = -1;
        return; 
    }

	//Lire la taille du fichier
	size_t size = lseek(fd,0,SEEK_END);
	lseek(fd,0,SEEK_SET);//on remet le curseur au début du fichier

	if(size == 0){
        write_all(pipes->reply_fd, "ERNF", 4);
        //close(pipes->reply_fd);
        //pipes->reply_fd = -1;
        close(fd);
        return;
    }

	//Lire le contenu du fichier
	char *buffer = malloc(size + 1);
	if(buffer == NULL){
		printf("Erreur d'allocation mémoire\n");
		close(fd);
		return; 
	}

	read(fd, buffer, size); 
	uint32_t len_be = htobe32(size); //pour ajoueter un caractère de fin de chaîne 
	send_reply_with_length(pipes, 0x4F4B, buffer, size);

	free(buffer); 
	close(fd); 

}

void print_stderr(uint64_t task_id){
	printf("STDERR\n");
	char path[100]; 
	sprintf(path,"tasks/%lu/stderr", task_id); //on met dans path le chemin du fichier stdout de la tâche
	
	int fd = open(path, O_RDONLY); //descripteur pour le fichier stderr
	if(fd < 0){
        write_all(pipes->reply_fd, "ERNR", 4);
        //close(pipes->reply_fd);
        //pipes->reply_fd = -1;
        return; 
    }

	//Lire la taille du fichier
	off_t size = lseek(fd,0,SEEK_END);
	lseek(fd,0,SEEK_SET);//on remet le curseur au début du fichier

	if(size == 0){
        write_all(pipes->reply_fd, "ERNF", 4);
        //close(pipes->reply_fd);
        //pipes->reply_fd = -1;
        close(fd);
        return;
    }

	//Lire le contenu du fichier
	char *buffer = malloc(size + 1);
	if(buffer == NULL){
		const char *err="Erreur d'allocation mémoire\n";
		send_reply_with_length(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		close(fd);
		return; 
	}

	size_t n=read(fd, buffer, size);
	if(n == 0){
		const char *err="Erreur de lecture du file\n";
		send_reply_with_length(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		free(buffer);
		close(fd);
		return; 
	}
	buffer[size] = '\0'; //pour ajoueter un caractère de fin de chaîne 
	send_reply_with_length(pipes, 0x4F4B /*OK*/, buffer, size);//on affiche le contenu du fichier
	free(buffer); 
	close(fd);

}

void terminate(void){
	send_reply(pipes, 0x4F4B /*OK*/, NULL, 0);
	free_pipes(pipes);
	exit(0);
}

void execute(uint16_t opcode, uint64_t task_id){
	//on appelle la bonne fonction selon la requête de tadmor
	switch(opcode){
			case 0x4c53://('LS') : LIST -- lister toutes les tâches
				list();
				break;
			case 0x4352://('CR') : CREATE -- créer une nouvelle tâche simple
				create();
				break;
			case 0x4342://('CB') : COMBINE -- créer une nouvelle tâche par combinaison de tâches préexistantes
				combine();
				break;
			case 0x524d://('RM') : REMOVE -- supprimer une tâche
				remove_task(task_id);
				break;
			case 0x5458://('TX') : TIMES_EXITCODES -- lister l'heure d'exécution et la valeur de retour de toutes les exécutions précédentes d'une tâche
				times_exitcodes(task_id);
				break;
			case 0x534f://('SO') : STDOUT -- afficher la sortie standard de la dernière exécution complète d'une tâche
				print_stdout(task_id);
				break;
			case 0x5345://('SE') : STDERR -- afficher la sortie erreur standard de la dernière exécution complète d'une tâche
				print_stderr(task_id);
				break;
			case 0x4b49://('TM') : TERMINATE -- terminer le démon
				terminate();
				break;
			default:
				//printf("Requête invalide\n");
				if (pipes) {
					const char *err = "Requête invalide\n";
				    printf("opcode: 0x%04X\n", opcode);

					send_reply(pipes, 0x4552, err, strlen(err));
				}
				break;
		}

    //si handler a pas fermé request-pipes on ferme pour pas bloquer le client
    /*if(pipes && pipes->reply_fd != -1){
        close(pipes->reply_fd);
        pipes->reply_fd = -1;
    }*/
}

int main(int argc, char *argv[]){
	printf("test démarrage démon\n");
	int opt;
	int pipeline_mode = 0;
	uint64_t minutes = 0;
	uint32_t hours = 0;
	uint8_t days = 0;
	int p_start = 0;
	while((opt = getopt(argc, argv, "FR:P:p:m:H:d:")) != -1){
		switch(opt) {
			case 'F':
				foreground = 1;
				break;
			case 'R':
				run_dir = strdup(optarg);
				break;
			case 'P':
				pipes_dir = strdup(optarg);
				break;
			case 'p':
				pipeline_mode = 1;
				p_start = optind - 1;
				break;
			case 'm':
				minutes = strtoull(optarg, NULL, 0);
				break;
			case 'H':
				hours = (uint32_t)strtoull(optarg, NULL, 0);
				break;
			case 'd':
				days = (uint8_t)strtoull(optarg, NULL, 0);
				break;
			default:
				exit(EXIT_FAILURE);
		}
	}

	if (pipeline_mode){
		printf("MODE PIPELINE ACTIVÉ\n");
		//recup taskid restant
		int nb_taskids = argc - optind;
		if (nb_taskids < 2) {
			fprintf(stderr, "il faut 2 task id pour un pipeline.\n");
			exit(EXIT_FAILURE);
		}
		uint64_t *taskids = malloc(sizeof(uint64_t) * nb_taskids);
		for (int i = 0; i < nb_taskids; i++) {
			taskids[i] = strtoull(argv[optind + i], NULL, 10);
		}
		
		printf("initiatlisation demon pour pipeline\n");

		if(!run_dir) run_dir = strdup(default_run_dir());
		if(!pipes_dir) pipes_dir = strdup(default_pipes_dir(run_dir));

		create_dir(run_dir);

		if(chdir(run_dir) < 0) { perror("chdir(run_dir)"); exit(EXIT_FAILURE); }

		pipes = init_pipes(pipes_dir);

		if(!pipes) { fprintf(stderr, "Erreur init pipes\n"); exit(EXIT_FAILURE); }

		load_all_tasks();
		printf("tâches chargées : %zu\n", tasks_count);
		combine_pipeline(taskids, nb_taskids, minutes, hours, days);
		exit(0);
	}

	if(!run_dir) run_dir = strdup(default_run_dir());
	if(!pipes_dir) pipes_dir = strdup(default_pipes_dir(run_dir));
	create_dir(run_dir);
	if(chdir(run_dir) < 0) { perror("chdir(run_dir)"); exit(EXIT_FAILURE); }
	pipes = init_pipes(pipes_dir);
	if(!pipes) { fprintf(stderr, "Erreur init pipes\n"); exit(EXIT_FAILURE); }
	load_all_tasks();
	printf("tâches chargées : %zu\n", tasks_count);
	printf("ID tâches chargées : ");
	for(size_t i=0; i<tasks_count; i++) printf("%lu ", tasks[i].id);
	printf("\n");
	printf("DÉMON LANCÉ\n");
	while(1){
		time_t now = time(NULL);
		struct tm *current = localtime(&now);
		request_t request;
		int r = read_request(pipes, &request);
		if(r == 1){
			execute(request.opcode, request.task_id);
		} else if(r == -1){
			if(pipes->reply_fd != -1){ close(pipes->reply_fd); pipes->reply_fd = -1; }
		}
		for(size_t i=0; i<tasks_count; i++){
			if(to_run_or_not_to_run(&tasks[i], current)){
				pid_t pid = fork();
				if(pid==0){ uint16_t res = run_task(&tasks[i]); _exit(res); }
			}
		}
		cooldown();
	}
	return 0;
}