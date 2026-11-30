#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <time.h>
#include <errno.h>

#define PORT 8080
#define MAX 1000

typedef struct
{
    int accno;
    char name[50];
    char pin[5];
    long long balance;
} Account;

Account accounts[MAX];

pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

/* Read one complete line from TCP socket */
int read_line(int sock, char *buffer, int size)
{
    int i = 0;
    char ch;

    while (i < size - 1)
    {
        int n = recv(sock, &ch, 1, 0);

        if (n <= 0)
            return 0;

        if (ch == '\n')
            break;

        if (ch != '\r')
            buffer[i++] = ch;
    }

    buffer[i] = '\0';
    return 1;
}

/* Send one complete line */
void send_line(int sock, const char *message)
{
    char buffer[4096];

    snprintf(buffer, sizeof(buffer), "%s\n", message);

    int len = strlen(buffer);
    int sent = 0;

    while (sent < len)
    {
        int n = send(sock, buffer + sent, len - sent, 0);

        if (n <= 0)
            return;

        sent += n;
    }
}

/* Load account data from file */
int load_accounts()
{
    FILE *fp = fopen("accounts.txt", "r");

    if (fp == NULL)
        return 0;

    int count = 0;

    while (count < MAX &&
           fscanf(fp, "%d %49s %4s %lld",
                  &accounts[count].accno,
                  accounts[count].name,
                  accounts[count].pin,
                  &accounts[count].balance) == 4)
    {
        count++;
    }

    fclose(fp);
    return count;
}

/* Save accounts using a temporary file */
int save_accounts(int count)
{
    FILE *fp = fopen("accounts.tmp", "w");

    if (fp == NULL)
        return 0;

    for (int i = 0; i < count; i++)
    {
        fprintf(fp, "%d %s %s %lld\n",
                accounts[i].accno,
                accounts[i].name,
                accounts[i].pin,
                accounts[i].balance);
    }

    int success = fflush(fp) == 0;

    if (success && fsync(fileno(fp)) != 0)
        success = 0;

    if (fclose(fp) != 0)
        success = 0;

    if (!success)
    {
        remove("accounts.tmp");
        return 0;
    }

    if (rename("accounts.tmp", "accounts.txt") != 0)
    {
        remove("accounts.tmp");
        return 0;
    }

    return 1;
}

/* Find account using account number */
int find_account(int count, int accno)
{
    for (int i = 0; i < count; i++)
    {
        if (accounts[i].accno == accno)
            return i;
    }

    return -1;
}

/* Write transaction into audit file */
int audit(char *type, int acc1, int acc2,
          long long amount, char *status)
{
    FILE *fp = fopen("audit.log", "a");

    if (fp == NULL)
        return 0;

    time_t now = time(NULL);

    char *timestamp = ctime(&now);

    if (timestamp != NULL)
        timestamp[strcspn(timestamp, "\n")] = '\0';

    fprintf(fp, "%s | %s | %d | %d | %lld.%02lld | %s\n",
            timestamp ? timestamp : "Unknown time",
            type, acc1, acc2,
            amount / 100, amount % 100,
            status);

    int success = fflush(fp) == 0;

    if (success && fsync(fileno(fp)) != 0)
        success = 0;

    if (fclose(fp) != 0)
        success = 0;

    return success;
}

/* Convert amount into paise */
long long get_amount(char *input)
{
    char *end;
    errno = 0;

    double amount = strtod(input, &end);

    if (end == input || *end != '\0' ||
        errno != 0 || amount <= 0 ||
        amount > 1000000000.0)
        return 0;

    long long paise = (long long)(amount * 100 + 0.5);

    if (paise <= 0 ||
        amount * 100 - paise > 0.001 ||
        paise - amount * 100 > 0.001)
        return 0;

    return paise;
}

/* Create new account */
void create_account(int sock)
{
    char name[50], pin[20];
    char request[200];

    if (!read_line(sock, request, sizeof(request)))
        return;

    if (sscanf(request, "%49s %19s", name, pin) != 2)
    {
        send_line(sock, "Invalid details.");
        return;
    }

    if (strlen(pin) != 4 ||
        strspn(pin, "0123456789") != 4)
    {
        send_line(sock, "PIN must contain exactly 4 digits.");
        return;
    }

    pthread_mutex_lock(&lock);

    int count = load_accounts();

    if (count >= MAX)
    {
        pthread_mutex_unlock(&lock);
        send_line(sock, "Account limit reached.");
        return;
    }

    int new_acc = 1001;

    for (int i = 0; i < count; i++)
    {
        if (accounts[i].accno >= new_acc)
            new_acc = accounts[i].accno + 1;
    }

    accounts[count].accno = new_acc;
    strcpy(accounts[count].name, name);
    strcpy(accounts[count].pin, pin);
    accounts[count].balance = 0;

    if (save_accounts(count + 1) &&
        audit("CREATE", new_acc, 0, 0, "SUCCESS"))
    {
        char response[100];

        snprintf(response, sizeof(response),
                 "Account created successfully! Account number: %d",
                 new_acc);

        send_line(sock, response);
    }
    else
    {
        send_line(sock, "Account creation or audit failed.");
    }

    pthread_mutex_unlock(&lock);
}

/* Login */
int login(int sock)
{
    char request[100];
    int accno;
    char pin[20];

    if (!read_line(sock, request, sizeof(request)))
        return 0;

    if (sscanf(request, "%d %19s", &accno, pin) != 2)
    {
        send_line(sock, "Invalid login details.");
        return 0;
    }

    pthread_mutex_lock(&lock);

    int count = load_accounts();
    int index = find_account(count, accno);

    int success = 0;

    if (index != -1 &&
        strcmp(accounts[index].pin, pin) == 0)
        success = 1;

    pthread_mutex_unlock(&lock);

    if (success)
        send_line(sock, "LOGIN_OK");
    else
        send_line(sock, "Invalid account number or PIN.");

    return success ? accno : 0;
}

/* Check balance */
void check_balance(int sock, int accno)
{
    char response[100];

    pthread_mutex_lock(&lock);

    int count = load_accounts();
    int index = find_account(count, accno);

    if (index != -1)
    {
        snprintf(response, sizeof(response),
                 "Your balance is Rs. %lld.%02lld",
                 accounts[index].balance / 100,
                 accounts[index].balance % 100);
    }
    else
    {
        strcpy(response, "Account not found.");
    }

    pthread_mutex_unlock(&lock);

    send_line(sock, response);
}

/* Deposit */
void deposit(int sock, int accno)
{
    char request[100];

    if (!read_line(sock, request, sizeof(request)))
        return;

    long long amount = get_amount(request);

    if (amount <= 0)
    {
        send_line(sock, "Invalid amount.");
        return;
    }

    pthread_mutex_lock(&lock);

    int count = load_accounts();
    int index = find_account(count, accno);

    int success = 0;

    if (index != -1 &&
        accounts[index].balance <= 100000000000LL - amount)
    {
        accounts[index].balance += amount;

        if (save_accounts(count))
        {
            success = audit("DEPOSIT", accno, 0,
                            amount, "SUCCESS");

            if (!success)
            {
                accounts[index].balance -= amount;
                save_accounts(count);
            }
        }
    }

    pthread_mutex_unlock(&lock);

    if (success)
        send_line(sock, "Deposit successful.");
    else
    {
        audit("DEPOSIT", accno, 0, amount, "FAILED");
        send_line(sock, "Deposit failed.");
    }
}

/* Withdraw */
void withdraw(int sock, int accno)
{
    char request[100];

    if (!read_line(sock, request, sizeof(request)))
        return;

    long long amount = get_amount(request);

    if (amount <= 0)
    {
        send_line(sock, "Invalid amount.");
        return;
    }

    pthread_mutex_lock(&lock);

    int count = load_accounts();
    int index = find_account(count, accno);

    int success = 0;

    if (index != -1 &&
        accounts[index].balance >= amount)
    {
        accounts[index].balance -= amount;

        if (save_accounts(count))
        {
            success = audit("WITHDRAW", accno, 0,
                            amount, "SUCCESS");

            if (!success)
            {
                accounts[index].balance += amount;
                save_accounts(count);
            }
        }
    }

    pthread_mutex_unlock(&lock);

    if (success)
        send_line(sock, "Withdrawal successful.");
    else
    {
        audit("WITHDRAW", accno, 0, amount, "FAILED");
        send_line(sock, "Withdrawal failed. Check balance.");
    }
}

/* Transfer money */
void transfer(int sock, int sender)
{
    char request[100];

    if (!read_line(sock, request, sizeof(request)))
        return;

    int receiver;
    char amount_text[50];

    if (sscanf(request, "%d %49s", &receiver, amount_text) != 2)
    {
        send_line(sock, "Invalid transfer details.");
        return;
    }

    long long amount = get_amount(amount_text);

    if (amount <= 0 || receiver == sender)
    {
        send_line(sock, "Invalid transfer details.");
        return;
    }

    pthread_mutex_lock(&lock);

    int count = load_accounts();

    int from = find_account(count, sender);
    int to = find_account(count, receiver);

    int success = 0;

    if (from != -1 && to != -1 &&
        accounts[from].balance >= amount &&
        accounts[to].balance <= 100000000000LL - amount)
    {
        long long old_from = accounts[from].balance;
        long long old_to = accounts[to].balance;

        accounts[from].balance -= amount;
        accounts[to].balance += amount;

        if (save_accounts(count))
        {
            success = audit("TRANSFER", sender, receiver,
                            amount, "SUCCESS");

            if (!success)
            {
                accounts[from].balance = old_from;
                accounts[to].balance = old_to;
                save_accounts(count);
            }
        }
        else
        {
            accounts[from].balance = old_from;
            accounts[to].balance = old_to;
        }
    }

    pthread_mutex_unlock(&lock);

    if (success)
        send_line(sock, "Transfer successful.");
    else
    {
        audit("TRANSFER", sender, receiver,
              amount, "FAILED");
        send_line(sock, "Transfer failed. Check account or balance.");
    }
}

/* Display transaction history */

void history(int sock, int accno)
{
    FILE *fp;
    char line[300];
    char result[3500] = "Transaction History:\n";
    int found = 0;

    pthread_mutex_lock(&lock);

    fp = fopen("audit.log", "r");

    if (fp != NULL)
    {
        while (fgets(line, sizeof(line), fp) != NULL)
        {
            char timestamp[80], type[20], status[20];
            int from, to;
            double amount;

            if (sscanf(line,
                "%79[^|] | %19[^|] | %d | %d | %lf | %19s",
                timestamp, type, &from, &to,
                &amount, status) == 6)
            {
                if (from == accno || to == accno)
                {
                    if (strlen(result) + strlen(line) < sizeof(result) - 1)
                    {
                        strcat(result, line);
                        found = 1;
                    }
                }
            }
        }

        fclose(fp);
    }

    pthread_mutex_unlock(&lock);

    if (!found)
        strcpy(result, "No transactions found.");

    send_line(sock, result);
}
/* Handle each connected client */
void *handle_client(void *arg)
{
    int sock = *(int *)arg;
    free(arg);

    char request[200];
    int accno = 0;

    send_line(sock, "Welcome to Banking System!");

    while (read_line(sock, request, sizeof(request)))
    {
        if (strcmp(request, "CREATE") == 0)
        {
            create_account(sock);
        }
        else if (strcmp(request, "LOGIN") == 0)
        {
            accno = login(sock);
        }
        else if (strcmp(request, "BALANCE") == 0 && accno != 0)
        {
            check_balance(sock, accno);
        }
        else if (strcmp(request, "DEPOSIT") == 0 && accno != 0)
        {
            deposit(sock, accno);
        }
        else if (strcmp(request, "WITHDRAW") == 0 && accno != 0)
        {
            withdraw(sock, accno);
        }
        else if (strcmp(request, "TRANSFER") == 0 && accno != 0)
        {
            transfer(sock, accno);
        }
        else if (strcmp(request, "HISTORY") == 0 && accno != 0)
        {
            history(sock, accno);
        }
        else if (strcmp(request, "LOGOUT") == 0)
        {
            accno = 0;
            send_line(sock, "Logged out successfully.");
        }
        else if (strcmp(request, "EXIT") == 0)
        {
            break;
        }
        else
        {
            send_line(sock, "Invalid request. Login first.");
        }
    }

    close(sock);
    return NULL;
}

/* Main server */
int main()
{
    int server;
    struct sockaddr_in address;
    pthread_t thread;

    FILE *fp = fopen("accounts.txt", "a");
    if (fp != NULL)
        fclose(fp);

    fp = fopen("audit.log", "a");
    if (fp != NULL)
        fclose(fp);

    server = socket(AF_INET, SOCK_STREAM, 0);

    if (server < 0)
    {
        perror("Socket error");
        return 1;
    }

    int option = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR,
               &option, sizeof(option));

    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORT);

    if (bind(server, (struct sockaddr *)&address,
             sizeof(address)) < 0)
    {
        perror("Bind failed");
        close(server);
        return 1;
    }

    if (listen(server, 10) < 0)
    {
        perror("Listen failed");
        close(server);
        return 1;
    }

    printf("Banking Server running on port %d...\n", PORT);

    while (1)
    {
        int *client = malloc(sizeof(int));

        if (client == NULL)
            continue;

        *client = accept(server, NULL, NULL);

        if (*client < 0)
        {
            free(client);
            continue;
        }

        if (pthread_create(&thread, NULL,
                           handle_client, client) != 0)
        {
            close(*client);
            free(client);
            continue;
        }

        pthread_detach(thread);
    }

    close(server);
    return 0;
}
