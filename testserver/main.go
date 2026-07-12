package main

import (
	"context"
	"errors"
	"io"
	"log"
	"net/http"
	"os"
	"os/signal"
	"syscall"

	"github.com/coder/websocket"
	"golang.org/x/term"
)

func shell(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "Method Not Allowed", http.StatusMethodNotAllowed)
		return
	}

	// upgrade protocol
	conn, err := websocket.Accept(w, r, nil)
	if err != nil {
		return
	}
	defer conn.CloseNow()

	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()

	netconn := websocket.NetConn(ctx, conn, websocket.MessageBinary)
	defer netconn.Close()

	// switch stdin to raw mothed
	fd := int(os.Stdin.Fd())
	oldState, err := term.MakeRaw(fd)
	if err == nil {
		defer term.Restore(fd, oldState)
	} else {
		log.Println("Faild to switch stdin to raw mothed")
	}

	// start a goroutine to read data from websocket and print
	errNotify := make(chan error, 1)
	go func() {
		_, err := io.Copy(os.Stdout, netconn)
		errNotify <- err
		close(errNotify)
	}()
	// read data from stdin and send to client
	_, err = io.Copy(netconn, os.Stdin)
	if err != nil {
		log.Println(err)
	}

	log.Println(<-errNotify)
}

func main() {
	http.HandleFunc("/shell", shell)
	serverErr := make(chan error, 1)

	go func() {
		if err := http.ListenAndServe(":5555", nil); !errors.Is(
			err, http.ErrServerClosed,
		) {
			serverErr <- err
		}
		close(serverErr)
	}()

	stop := make(chan os.Signal, 1)
	signal.Notify(stop, os.Interrupt, syscall.SIGTERM)
	select {
	case err := <-serverErr:
		log.Println(err)
	case <-stop:
		log.Println("Shutdown server")
	}
}
