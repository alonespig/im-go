package cmd

import (
	"fmt"
	"os"
	"os/signal"
	"syscall"

	"github.com/spf13/cobra"

	"goim/internal/app"
	"goim/pkg/config"
	"goim/pkg/logger"
)

// configPath is the only configuration file the server reads. It lives at the
// repository root (or the working directory) and is gitignored.
const configPath = "config.yaml"

func newServerCmd() *cobra.Command {
	cmd := &cobra.Command{
		Use:   "server",
		Short: "Run one GoIM node",
		Args:  cobra.NoArgs,
		RunE:  runServer,
	}
	cmd.Flags().String("node-id", "", "override server.node_id from config.yaml")
	cmd.Flags().Int("port", 0, "override server.port from config.yaml")
	return cmd
}

func init() {
	rootCmd.AddCommand(newServerCmd())
}

func runServer(cmd *cobra.Command, _ []string) error {
	cfg, err := config.Load(configPath)
	if err != nil {
		return err
	}
	if cmd.Flags().Changed("node-id") {
		v, err := cmd.Flags().GetString("node-id")
		if err != nil {
			return err
		}
		cfg.Server.NodeID = v
	}
	if cmd.Flags().Changed("port") {
		v, err := cmd.Flags().GetInt("port")
		if err != nil {
			return err
		}
		cfg.Server.Port = v
	}
	if err := cfg.Validate(); err != nil {
		return fmt.Errorf("invalid configuration: %w", err)
	}
	if err := logger.Init(cfg.Logger.Level, cfg.Logger.Format, cfg.Server.NodeID); err != nil {
		return fmt.Errorf("init logger: %w", err)
	}
	defer func() {
		_ = logger.Sync()
	}()

	ctx, stop := signal.NotifyContext(cmd.Context(), os.Interrupt, syscall.SIGTERM)
	defer stop()

	application, err := app.New(cfg, app.Options{})
	if err != nil {
		return err
	}
	return application.Run(ctx)
}
