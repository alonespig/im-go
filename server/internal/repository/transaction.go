package repository

import (
	"context"

	"gorm.io/gorm"
)

type transactionContextKey struct{}

// Transactor 定义业务层可见的事务边界，具体数据库事务实现保留在 Repository 层。
type Transactor interface {
	WithinTransaction(ctx context.Context, fn func(txCtx context.Context) error) error
}

type gormTransactor struct {
	db *gorm.DB
}

// NewTransactor 创建基于 GORM 的事务管理器。
func NewTransactor(db *gorm.DB) Transactor {
	return &gormTransactor{db: db}
}

func (t *gormTransactor) WithinTransaction(ctx context.Context, fn func(context.Context) error) error {
	if tx := transactionFromContext(ctx); tx != nil {
		return fn(ctx)
	}
	return t.db.WithContext(ctx).Transaction(func(tx *gorm.DB) error {
		return fn(context.WithValue(ctx, transactionContextKey{}, tx))
	})
}

func transactionFromContext(ctx context.Context) *gorm.DB {
	if ctx == nil {
		return nil
	}
	tx, _ := ctx.Value(transactionContextKey{}).(*gorm.DB)
	return tx
}

func databaseFor(ctx context.Context, fallback *gorm.DB) *gorm.DB {
	if tx := transactionFromContext(ctx); tx != nil {
		return tx.WithContext(ctx)
	}
	return fallback.WithContext(ctx)
}
