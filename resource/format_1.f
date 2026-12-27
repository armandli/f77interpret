C     FORMATS: the edit descriptors, repeat counts, groups, reversion,
C     scale factors, and formats that a program makes
      PROGRAM FORMTS
      INTEGER I
      REAL X
      CHARACTER*20 FMT
      X = 1234.5678
      PRINT 10, 42, 42, -42, 123456
10    FORMAT (1X, 'I  |', I6, '|', I6.4, '|', I6, '|', I4, '|')
      PRINT 20, X, X, X, X
20    FORMAT (1X, 'F  |', F10.2, '|', F10.0, '|', E12.4, '|', D12.4)
      PRINT 30, X, X, 0.5, 1E10
30    FORMAT (1X, 'G,E|', E12.4E3, '|', 1P, E12.4, '|', 0P, 2G12.4)
      PRINT 40, .TRUE., 'ABCDEF', 'ABCDEF', 'ABCDEF'
40    FORMAT (1X, 'L,A|', L3, '|', A, '|', A3, '|', A8, '|')
      PRINT 50, 1, 2, 3
50    FORMAT (1X, 'T,X|', T10, I1, T20, I1, 3X, I1, TL8, '*', TR2, '#')
      PRINT 60, 5, 5, -5
60    FORMAT (1X, 'SP |', SP, I4, SS, I4, SP, I4)
      PRINT 70, 255, 255, 255
70    FORMAT (1X, 'BZO|', B10.9, Z6, O6)
      PRINT 80, (1.5, -2.5), 3HABC
80    FORMAT (1X, 'CPX|', '(', F5.2, ',', F5.2, ')', 1X, A3, 4H END)
C     a slash ends a record, a colon the format if no items are left
      PRINT 90, 1, 2, 3
90    FORMAT (1X, 'TWO', I3 / 1X, 'RECORDS', 2(I3, :, ' AND'))
C     more items than descriptors: the last group is used again
      PRINT 100, 7, (I, I * I, I = 1, 5)
100   FORMAT (1X, 'REVERSION', I3 / (1X, 2('  <', I2, I4, '>')))
C     formats as character constants and variables
      PRINT '(1X, 3(I3, A))', 1, 'A', 2, 'B', 3, 'C'
      DO 110 I = 1, 3
        WRITE (FMT, '(''(1X,F10.'', I1, '')'')') I
110     PRINT FMT, X
C     a field that is too small is filled with asterisks
      PRINT '(1X, I3, F4.1)', 12345, -123.4
      END
