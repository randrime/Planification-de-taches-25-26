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


#include "request.h"
#include "util.h"
#include "exec.h"
#include "types.h"
#include <communication.h>

static communication_pipes *pipes = NULL;

char *default_dir(){
    static char path[256];
    const char *user = getenv("USER");
    
    if(user == NULL){
        struct passwd *pw = getpwuid(getuid());
        user =pw->pw_name;
    }
    
    snprintf(path, sizeof(path), "/tmp/%s/erraid/pipes", user);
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
    char *dates=malloc(count*64);
	int pos_dates=0;
	if(!dates){
		perror("malloc date");
		close(fd);
		return -1;
	}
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

		//conversions
		int64_t time = be64toh(time_bigendian);
		uint16_t exitcode = be16toh(exitcode_bigendian);

		//conversion en date lisible
        if(time>0){
            char* date =ctime((time_t*)&time);
            if(date){
				size_t len= strlen(date);
            	if(len > 0 && date[len-1] == '\n') date[len-1] = '\0';

                // Construire la ligne à envoyer
               pos_dates += snprintf(dates+pos_dates, count*64 - pos_dates, "date : %s | %s\n", date, exitcode==0xFFFF ? "erreur" : "sortie");
            }
        }

		if(exitcode == 0xFFFF){
			printf("erreur\n");
		}else{
			printf("sortie\n");
		}
	}
	if(pipes){
	    send_reply(pipes, 0x4f4b /*OK*/, dates, pos_dates);
    }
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

void list(void){
	DIR *dirp;
	struct dirent *entry; //stocker entrées du répertoire
	char **tab_id = NULL; //tab pour les noms des réportoires
	size_t count = 0; //nb d'id dans le répertoire

	dirp = opendir("tasks");

	if(dirp == NULL){
		const char *err="impossiblme d'ouvrir tasks";
		perror("opendir");
		send_reply(pipes,0x4552 /*ER*/,(void*)err, strlen(err));
		return;
	}

	//parcours de tasks
	while ((entry=readdir(dirp))){
    	if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0){
    		continue;
    	}

    	if(is_number(entry->d_name)){ //vérifie si le nom est un nombre
    		char **tmp = realloc(tab_id,sizeof(char*) * (count+1)); //ajout de l'id au tab
    		if(!tmp){
    			perror("realloc");
				//on libère l'espace
				for(size_t j=0;j<count;j++) free(tab_id[j]);
				free(tab_id);
    			closedir(dirp);
    			return;
    		}
			tab_id = tmp;
    		tab_id[count] = strdup(entry->d_name); //copie du nom de l'id dans le tab

    		count++;
    	}
    }
    closedir(dirp);

    if(count ==0){
    	const char *msg="Aucune tâche trouvée";
		send_reply(pipes, 0x4f4b /*OK*/, (void*)msg, strlen(msg));
    	return;
    }

	//trier les id
    qsort(tab_id,count,sizeof(char*), comparer_string);

	size_t bufsize = 4096 ; //4096 car taille max d'un message dans un tube 
	char *buffer = malloc(bufsize);
	if(buffer == NULL){
		perror("malloc buffer list");
		//libération de tab_id
		for(size_t j=0;j<count;j++){
			free(tab_id[j]);
		}
		free(tab_id);
		return;
	}
	size_t pos = 0;

	//pour chaque id on lit les fichiers minute, hour, day et on construit la chaîne à envoyer
    for(size_t i = 0;i<count; i++){
    	char path[256]; //pour stocker le chemin des fichiers
		snprintf(path,sizeof(path), "tasks/%s",tab_id[i]);

		char minute[64]; 
		char hour[64];
		char day[64];

		char pmin[256];
		char phour[256];
		char pday[256];
		
		//chemins vers les fichiers minute, hour, day
		snprintf(pmin, sizeof(pmin), "tasks/%s/minute", path);
		snprintf(phour, sizeof(phour), "tasks/%s/hour", path);
		snprintf(pday, sizeof(pday), "tasks/%s/day", path);

		//lecture des fichier
		if(read_text_file(pmin, minute, sizeof(minute)) < 0) continue ; 
		if(read_text_file(phour, hour, sizeof(hour)) < 0) continue ;
		if(read_text_file(pday, day, sizeof(day)) < 0) continue ;

		//lecture du type de la tâche
		uint16_t type;
		char type_path[256];
		snprintf(type_path, sizeof(type_path), "tasks/%s/type", path);

    	/*if(read_uint16_be(path, &type)==0){
    		char *str;
	    	switch(type){
	    		case 0x5349:
	    			str = "simple";
	    			break;
	    		case 0x5351:
	    			str= "sequence";
	    			break;
	    		default:
	    			str="mystere";
	    			break;
	    	}
				 int needed = snprintf(NULL, 0, "%s %s\n", tab_id[i], str);
				if (pos + needed + 1 > bufsize) {
					bufsize *= 2;
					buffer = realloc(buffer, bufsize);
				}
				pos += snprintf(buffer + pos, bufsize - pos, "%s %s\n", tab_id[i], str);
	    		//printf("%s %s\n", tab_id[i],str);
    		}

    		free(tab_id[i]);
   		} */

		if(read_uint16_be(type_path, &type) !=0) continue; //si erreur lecture type on passe à l'id suivant
		
		char cmd[1024] = {0}; //pour stocker la commande

		//Pour les taches simples (SI) 
		if(type == 0x5349){ 
			char cmd_path[256];
			snprintf(cmd_path, sizeof(cmd_path), "%s/cmd", path);

			if(read_text_file(cmd_path, cmd, sizeof(cmd)) < 0){
				strcpy(cmd, "??"); 
			}
		}

		//Pour les taches de séquence (SQ)
		else if(type == 0x5351){
			int idx =0; //index pour les commandes de la séquence
			int first_cmd = 1 ; 

			while(1){
				char seq_cmd_path[256]; //chemin vers la cmd de la séquence
				char seq_cmd[256]; //pour stocker la commande lue
				
				snprintf(seq_cmd_path, sizeof(seq_cmd_path), "%s/seq_cmd_%d", path, idx);
				
				if(read_text_file(seq_cmd_path, seq_cmd, sizeof(seq_cmd)) < 0) break; 

				//on ajoute successivement les commandes de la séquence
				if(!first_cmd){
					strcat(cmd, " ; ");
				}

				strcat(cmd,"( ");
				strcat(cmd, seq_cmd);
				strcat(cmd, " )");

				first_cmd = 0; 
				idx++; 
			}

			if(cmd[0] == '\0'){ //aucune commande lue
				strcpy(cmd, "??");
			}
		}else{
			strcpy(cmd, "??"); //type inconnu
		}
		
		//la ligne que l'on va envoyer
		int res = snprintf(NULL, 0, "%s: %s  %s  %s %s\n", tab_id[i],minute,hour,day,cmd);
		if(pos + res + 1 > bufsize){
			bufsize *=2;
			buffer = realloc(buffer, bufsize);
		}

		pos += snprintf(buffer + pos, bufsize - pos, "%s: %s  %s  %s %s\n", tab_id[i],minute,hour,day,cmd);
		free(tab_id[i]);
	}
	free(tab_id);
	buffer[pos] = '\0';
	send_reply(pipes, 0x4f4b /*OK*/, buffer, (size_t)pos);
	free(buffer);


    	/*if(tab_id){
    		free(tab_id);
    	}
	
		if(pipes){
			if (pos == 0) {
				const char *msg = "pb client\n";
				send_reply(pipes, 0x4f4b, (void*)msg, strlen(msg));
			} else {
				buffer[pos] = '\0';
				//fprintf(stderr, "[daemon] Envoi LIST (%zu bytes)\n", pos);
				send_reply(pipes, 0x4f4b, buffer, (size_t)pos);
			}
    		free(buffer);
		
		}else{
    		const char *err="Problème de pipe";
			if(pipes) send_reply(pipes,0x4552,(void*)err, strlen(err));
		}*/
	
}

void create(void){
	printf("CREATE\n");
}

void combine(void){
	printf("COMBINE\n");
}

void remove_task(uint64_t task_id){
	printf("REMOVE_TASK\n");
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
		const char *err="Erreur lors de l'ouverture du fichier\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		return; 
	}

	//Lire la taille du fichier
	off_t size = lseek(fd,0,SEEK_END);
	lseek(fd,0,SEEK_SET);//on remet le curseur au début du fichier

	if(size == 0){
		const char *err="Erreur : le fichier est vide\n";
		close(fd);
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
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
	buffer[size] = '\0'; //pour ajoueter un caractère de fin de chaîne 
	send_reply(pipes, 0x4F4B /*OK*/, buffer, size);
	free(buffer); 
	close(fd); 

}

void print_stderr(uint64_t task_id){
	printf("STDERR\n");
	char path[100]; 
	sprintf(path,"tasks/%lu/stderr", task_id); //on met dans path le chemin du fichier stdout de la tâche
	
	int fd = open(path, O_RDONLY); //descripteur pour le fichier stderr
	if(fd < 0){
		const char *err="Erreur lors de l'ouverture du fichier \n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		return; 
	}

	//Lire la taille du fichier
	off_t size = lseek(fd,0,SEEK_END);
	lseek(fd,0,SEEK_SET);//on remet le curseur au début du fichier

	if(size == 0){
		const char *err="Erreur : le fichier est vide\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		close(fd);
		return; 
	}

	//Lire le contenu du fichier
	char *buffer = malloc(size + 1);
	if(buffer == NULL){
		const char *err="Erreur d'allocation mémoire\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		close(fd);
		return; 
	}

	size_t n=read(fd, buffer, size);
	if(n == 0){
		const char *err="Erreur de lecture du file\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		free(buffer);
		close(fd);
		return; 
	}
	buffer[size] = '\0'; //pour ajoueter un caractère de fin de chaîne 
	send_reply(pipes, 0x4F4B /*OK*/, buffer, size);//on affiche le contenu du fichier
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
}

int main(){
	char *pipes_dir = default_dir();
	 //printf("chemin pipes: %s\n", pipes_dir);
	//initialiser la communication

	pipes = init_pipes(pipes_dir);

	if(!pipes){
		fprintf(stderr, "Erreur init pipes\n");
		exit(EXIT_FAILURE);
	}


	//chargement toutes les taches de l'arborescence
	load_all_tasks(); //ça récupère tasks[] et nb_tasks
	//printf("tâches chargées : %zu\n", tasks_count);

	list();

	printf("DÉMON LANCÉ\n");
	while(1){ //le démon ne s'arrête jamais sauf si on lui demande	
		time_t now = time(NULL);
		struct tm *current = localtime(&now);
		request_t request;
		int r = read_request(pipes, &request); //lecture requête depuis le tube de requêtes

		if(r == 1){
			execute(request.opcode, request.task_id); //exécution de la requête
		}


		//pour chaque task chargée
		for(size_t i=0; i<tasks_count; i++){
			if(to_run_or_not_to_run(&tasks[i], current)){ //vérifie si la task doit s'exécuter
				//si oui on l'exécute
				pid_t pid = fork();
				if(pid==0){//l'enfant exécute la tache tandis que le parent continue la boucle
					uint16_t res = run_task(&tasks[i]);
					_exit(res);
				}
				
			}
		}
		cooldown();
	}
	return 0;
}
