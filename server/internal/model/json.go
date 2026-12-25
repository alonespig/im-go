// Package model contains the GORM entities that map one-to-one to the tables
// defined in sql/init.sql. The SQL file is the schema authority; these structs
// only describe columns and never trigger AutoMigrate.
package model

import (
	"database/sql/driver"
	"encoding/json"
	"fmt"
)

// JSON is a raw JSON document stored in a MySQL JSON column. It implements
// driver.Valuer and sql.Scanner so scanning works consistently across drivers.
type JSON []byte

// Value implements driver.Valuer.
func (j JSON) Value() (driver.Value, error) {
	if len(j) == 0 {
		return nil, nil
	}
	if !json.Valid(j) {
		return nil, fmt.Errorf("model: invalid JSON value")
	}
	return string(j), nil
}

// Scan implements sql.Scanner.
func (j *JSON) Scan(src any) error {
	if j == nil {
		return fmt.Errorf("model: scan JSON into nil pointer")
	}
	switch v := src.(type) {
	case nil:
		*j = nil
	case []byte:
		*j = append((*j)[:0], v...)
	case string:
		*j = append((*j)[:0], v...)
	default:
		return fmt.Errorf("model: cannot scan %T into JSON", src)
	}
	return nil
}

// GormDataType tells GORM the column type when it is ever asked (no migration
// is performed, but this keeps schema inspection consistent).
func (JSON) GormDataType() string { return "json" }

// MarshalJSON returns the raw JSON document.
func (j JSON) MarshalJSON() ([]byte, error) {
	if len(j) == 0 {
		return []byte("null"), nil
	}
	return j, nil
}

// UnmarshalJSON replaces the document with a copy of data.
func (j *JSON) UnmarshalJSON(data []byte) error {
	*j = append((*j)[:0], data...)
	return nil
}
