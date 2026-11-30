#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>

#define PORT 8080
#define SERVER_IP "127.0.0.1"

/* Send one complete line */
void send_line(int sock, char *message)
{
    char buffer[200];

    snprintf(buffer, sizeof(buffer), "%s\n", message);

    int len = strlen(buffer);
    int sent = 0;

    while (sent < len)
    {
        int n = send(sock, buffer + sent, len - sent, 0);

        if (n <= 0)
        {
            printf("Server disconnected.\n");
            exit(1);
        }

        sent += n;
    }
}

/* Receive one complete line */
int receive_line(int sock, char *buffer, int size)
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

/* Read input from user */
void get_input(char *input, int size)
{
    if (fgets(input, size, stdin) == NULL)
    {
        input[0] = '\0';
        return;
    }

    input[strcspn(input, "\r\n")] = '\0';
}

int main()
{
    int sock;
    struct sockaddr_in server;
    char input[100];
    char response[4096];

    sock = socket(AF_INET, SOCK_STREAM, 0);

    if (sock < 0)
    {
        perror("Socket error");
        return 1;
    }

    server.sin_family = AF_INET;
    server.sin_port = htons(PORT);

    if (inet_pton(AF_INET, SERVER_IP,
                  &server.sin_addr) <= 0)
    {
        printf("Invalid server address.\n");
        close(sock);
        return 1;
    }

    if (connect(sock, (struct sockaddr *)&server,
                sizeof(server)) < 0)
    {
        perror("Connection failed");
        close(sock);
        return 1;
    }

    printf("\nConnected to Banking Server!\n");

    if (!receive_line(sock, response, sizeof(response)))
        goto end;

    printf("%s\n", response);

    while (1)
    {
        printf("\n========== BANKING SYSTEM ==========\n");
        printf("1. Create Account\n");
        printf("2. Login\n");
        printf("3. Exit\n");
        printf("Enter choice: ");

        get_input(input, sizeof(input));

        if (strcmp(input, "1") == 0)
        {
            send_line(sock, "CREATE");

            char name[50], pin[20], request[100];

            printf("Enter name (no spaces): ");
            get_input(name, sizeof(name));

            printf("Enter 4-digit PIN: ");
            get_input(pin, sizeof(pin));

            snprintf(request, sizeof(request),
                     "%s %s", name, pin);

            send_line(sock, request);

            if (!receive_line(sock, response, sizeof(response)))
                break;

            printf("\n%s\n", response);
        }

        else if (strcmp(input, "2") == 0)
        {
            char acc[30], pin[20], request[100];

            send_line(sock, "LOGIN");

            printf("Enter account number: ");
            get_input(acc, sizeof(acc));

            printf("Enter PIN: ");
            get_input(pin, sizeof(pin));

            snprintf(request, sizeof(request),
                     "%s %s", acc, pin);

            send_line(sock, request);

            if (!receive_line(sock, response, sizeof(response)))
                break;

            if (strcmp(response, "LOGIN_OK") != 0)
            {
                printf("%s\n", response);
                continue;
            }

            printf("\nLogin successful!\n");

            while (1)
            {
                printf("\n========== ACCOUNT MENU ==========\n");
                printf("1. Check Balance\n");
                printf("2. Deposit Money\n");
                printf("3. Withdraw Money\n");
                printf("4. Transfer Money\n");
                printf("5. Transaction History\n");
                printf("6. Logout\n");
                printf("Enter choice: ");

                get_input(input, sizeof(input));

                if (strcmp(input, "1") == 0)
                {
                    send_line(sock, "BALANCE");
                }

                else if (strcmp(input, "2") == 0)
                {
                    send_line(sock, "DEPOSIT");

                    printf("Enter amount: ");
                    get_input(input, sizeof(input));

                    send_line(sock, input);
                }

                else if (strcmp(input, "3") == 0)
                {
                    send_line(sock, "WITHDRAW");

                    printf("Enter amount: ");
                    get_input(input, sizeof(input));

                    send_line(sock, input);
                }

                else if (strcmp(input, "4") == 0)
                {
                    char receiver[30];
                    char amount[50];
                    char request[100];

                    send_line(sock, "TRANSFER");

                    printf("Enter receiver account number: ");
                    get_input(receiver, sizeof(receiver));

                    printf("Enter transfer amount: ");
                    get_input(amount, sizeof(amount));

                    snprintf(request, sizeof(request),
                             "%s %s", receiver, amount);

                    send_line(sock, request);
                }

                else if (strcmp(input, "5") == 0)
                {
                    send_line(sock, "HISTORY");
                }

                else if (strcmp(input, "6") == 0)
                {
                    send_line(sock, "LOGOUT");

                    if (!receive_line(sock, response, sizeof(response)))
                        goto end;

                    printf("%s\n", response);
                    break;
                }

                else
                {
                    printf("Invalid choice.\n");
                    continue;
                }

                if (!receive_line(sock, response, sizeof(response)))
                    goto end;

                printf("\n%s\n", response);
            }
        }

        else if (strcmp(input, "3") == 0)
        {
            send_line(sock, "EXIT");
            printf("Thank you for using Banking System.\n");
            break;
        }

        else
        {
            printf("Invalid choice. Try again.\n");
        }
    }

end:
    close(sock);
    return 0;
}
