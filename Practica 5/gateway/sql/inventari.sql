-- P4 · Ex5: inventari de dispositius a PostgreSQL
-- Ús (com a usuari postgres): psql -f inventari.sql

CREATE DATABASE inventari;
\c inventari

CREATE TABLE dispositius (
    device_id text PRIMARY KEY,        -- mateix identificador que el tag "node" d'InfluxDB
    ubicacio  text NOT NULL,
    latitud   double precision,        -- per al mapa de Grafana
    longitud  double precision
);

-- Si la taula ja existia sense coordenades:
-- ALTER TABLE dispositius ADD COLUMN latitud double precision, ADD COLUMN longitud double precision;
