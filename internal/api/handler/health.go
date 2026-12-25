// Package handler contains the HTTP handlers. Handlers only bind/validate
// input, call services and write responses; they never touch the database or
// Kafka directly.
package handler

import (
	"time"

	"github.com/gin-gonic/gin"

	"goim/internal/api/dto"
	"goim/internal/api/response"
	"goim/pkg/errcode"
)

// HealthHandler serves process liveness and node readiness probes.
type HealthHandler struct {
	nodeID     string
	instanceID string
	ready      func() bool
}

// NewHealthHandler builds a health handler. ready may be nil, in which case
// the node is never reported ready.
func NewHealthHandler(nodeID, instanceID string, ready func() bool) *HealthHandler {
	return &HealthHandler{nodeID: nodeID, instanceID: instanceID, ready: ready}
}

// Healthz reports that the process is alive and able to serve HTTP.
func (h *HealthHandler) Healthz(c *gin.Context) {
	response.Success(c, dto.HealthStatus{
		Status:     "ok",
		NodeID:     h.nodeID,
		InstanceID: h.instanceID,
		Time:       time.Now().UTC().Format(time.RFC3339Nano),
	})
}

// Readyz reports whether this node is ready to accept new traffic. It fails
// with the unavailable code (503) while the node is starting or draining.
func (h *HealthHandler) Readyz(c *gin.Context) {
	if h.ready == nil || !h.ready() {
		response.Fail(c, errcode.ErrUnavailable)
		return
	}
	response.Success(c, dto.HealthStatus{
		Status:     "ready",
		NodeID:     h.nodeID,
		InstanceID: h.instanceID,
		Time:       time.Now().UTC().Format(time.RFC3339Nano),
	})
}
