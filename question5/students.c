#include "server.h"

/*
 * The list of registered student IDs, loaded once from students.txt
 * before any thread starts. After that it is only read, never changed,
 * so the session threads can read it at the same time without a lock.
 */
static student_t students[MAX_STUDENTS];
static int num_students;

/**
 * students_load - reads the registered students, one per line: "ID Name"
 * @filename: the file (lines starting with '#' are comments)
 *
 * Return: the number of students loaded, or -1 if the file cannot be read
 */
int students_load(const char *filename)
{
	char line[LINE_LEN], *id, *name;
	FILE *fp = fopen(filename, "r");

	if (!fp)
	{
		perror(filename);
		return (-1);
	}
	while (num_students < MAX_STUDENTS && fgets(line, sizeof(line), fp))
	{
		line[strcspn(line, "\r\n")] = '\0';
		id = strtok(line, " \t");
		if (!id || id[0] == '#')
			continue;
		name = strtok(NULL, "");
		while (name && (*name == ' ' || *name == '\t'))
			name++;
		snprintf(students[num_students].id, ID_LEN, "%s", id);
		snprintf(students[num_students].name, NAME_LEN, "%s",
			 name && *name ? name : id);
		num_students++;
	}
	fclose(fp);
	return (num_students);
}

/**
 * student_find - looks up a student ID (authentication)
 * @id: the ID sent by the client
 *
 * Return: the student, or NULL if the ID is not registered
 */
const student_t *student_find(const char *id)
{
	int i;

	for (i = 0; i < num_students; i++)
		if (strcmp(students[i].id, id) == 0)
			return (&students[i]);
	return (NULL);
}
