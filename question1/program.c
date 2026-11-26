#include <stdio.h>
#include <stdlib.h>

#define NUM_TRANSACTIONS 6
#define FIRST_ID 1001

/**
 * struct transaction_s - One bank transaction
 *
 * @id: Transaction ID
 * @amount: Amount of money moved
 * @type: 'D' for a deposit, 'W' for a withdrawal
 */
typedef struct transaction_s
{
	int	id;
	double	amount;
	char	type;
} transaction_t;

/*
 * Global variables. An initialised global is stored in .data, the
 * uninitialised ones in .bss (zero-filled by the loader).
 */
double balance = 500.00;	/* opening balance, in .data */
double total_deposits;		/* in .bss */
double total_withdrawals;	/* in .bss */
int rejected_count;		/* withdrawals refused, in .bss */

/**
 * create_transactions - allocates and fills the list of transactions
 * @count: number of transactions to create
 *
 * Return: pointer to the heap array, or NULL if malloc() fails
 */
transaction_t *create_transactions(int count)
{
	static const double amounts[NUM_TRANSACTIONS] = {
		1200.00, 250.50, 300.00, 2000.00, 125.25, 75.75
	};
	static const char types[NUM_TRANSACTIONS] = {
		'D', 'W', 'D', 'W', 'W', 'D'
	};
	transaction_t *list;
	int i;

	list = malloc(count * sizeof(transaction_t));
	if (list == NULL)
		return (NULL);
	for (i = 0; i < count; i++)
	{
		list[i].id = FIRST_ID + i;
		list[i].amount = amounts[i % NUM_TRANSACTIONS];
		list[i].type = types[i % NUM_TRANSACTIONS];
	}
	return (list);
}

/**
 * process_transactions - applies every transaction to the balance
 * @list: the transactions
 * @count: number of transactions
 *
 * Description: a deposit is always accepted. A withdrawal is accepted
 * only if the balance covers it, otherwise it is rejected.
 *
 * Return: nothing
 */
void process_transactions(transaction_t *list, int count)
{
	int i;

	for (i = 0; i < count; i++)
	{
		if (list[i].type == 'D')
		{
			total_deposits += list[i].amount;
			balance += list[i].amount;
			printf("#%d  deposit     %9.2f   balance %9.2f\n",
			       list[i].id, list[i].amount, balance);
		}
		else if (list[i].amount <= balance)
		{
			total_withdrawals += list[i].amount;
			balance -= list[i].amount;
			printf("#%d  withdrawal  %9.2f   balance %9.2f\n",
			       list[i].id, list[i].amount, balance);
		}
		else
		{
			rejected_count++;
			printf("#%d  withdrawal  %9.2f   REJECTED: insufficient funds\n",
			       list[i].id, list[i].amount);
		}
	}
}

/**
 * print_summary - prints the totals and the final balance
 * @count: number of transactions processed
 *
 * Return: nothing
 */
void print_summary(int count)
{
	printf("----------------------------------------------\n");
	printf("Transactions processed : %d (%d rejected)\n",
	       count, rejected_count);
	printf("Total deposits         : %9.2f\n", total_deposits);
	printf("Total withdrawals      : %9.2f\n", total_withdrawals);
	printf("Final account balance  : %9.2f\n", balance);
}

/**
 * main - Entry point, runs the bank transaction simulation
 *
 * Return: EXIT_SUCCESS, or EXIT_FAILURE if memory cannot be allocated
 */
int main(void)
{
	transaction_t *list;
	int count = NUM_TRANSACTIONS;

	printf("Opening balance: %.2f\n", balance);
	list = create_transactions(count);
	if (list == NULL)
	{
		perror("malloc");
		return (EXIT_FAILURE);
	}
	process_transactions(list, count);
	print_summary(count);
	free(list);
	return (EXIT_SUCCESS);
}
